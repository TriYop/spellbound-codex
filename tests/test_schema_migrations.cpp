#include "preset_builder/adapters/database.hpp"
#include "preset_builder/adapters/schema_migrations.hpp"
#include "preset_builder/adapters/sqlite_preset_repository.hpp"
#include "preset_builder/adapters/sqlite_track_repository.hpp"
#include "preset_builder/domain/track.hpp"

#include <audioplugins/common/analysis/SpellboundPaths.h>
#include <doctest.h>
#include <sqlite3.h>

#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <locale>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;

namespace {

struct TempDir {
    fs::path path;
    TempDir() {
        static int n = 0;
        path = fs::temp_directory_path() /
               ("mt_schema_test_" + std::to_string(static_cast<long>(::getpid())) + "_" + std::to_string(n++));
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempDir() { std::error_code ec; fs::remove_all(path, ec); }
};

void rawExec(const fs::path& file, const char* sql) {
    sqlite3* db = nullptr;
    REQUIRE(sqlite3_open(file.string().c_str(), &db) == SQLITE_OK);
    char* err = nullptr;
    const int rc = sqlite3_exec(db, sql, nullptr, nullptr, &err);
    if (err) sqlite3_free(err);
    sqlite3_close(db);
    REQUIRE(rc == SQLITE_OK);
}

bool hasColumn(sqlite3* db, const char* table, const char* column) {
    sqlite3_stmt* st = nullptr;
    const std::string sql = std::string("PRAGMA table_info(") + table + ");";
    sqlite3_prepare_v2(db, sql.c_str(), -1, &st, nullptr);
    bool found = false;
    while (sqlite3_step(st) == SQLITE_ROW)
        if (std::string(reinterpret_cast<const char*>(sqlite3_column_text(st, 1))) == column) found = true;
    sqlite3_finalize(st);
    return found;
}

pb::Track baseTrack(const std::string& hash) {
    pb::Track t;
    t.id.hash = hash;
    t.path    = "/music/" + hash + ".flac";
    t.addedAt = "2026-01-01T00:00:00Z";
    return t;
}

} // namespace

TEST_CASE("fresh_db_is_latest_version") {
    pb::Database db(":memory:");
    CHECK(db.schemaVersion() == pb::latestSchemaVersion());
    CHECK(db.schemaVersion() == 2);
    CHECK(hasColumn(db.handle(), "tracks", "codec"));
    CHECK(hasColumn(db.handle(), "track_analysis", "band_width_db"));
}

TEST_CASE("v1_db_migrates_to_v2_preserving_rows") {
    TempDir dir;
    const auto file = dir.path / "v1.db";
    rawExec(file, R"(
        CREATE TABLE tracks (id TEXT PRIMARY KEY, path TEXT, file_size INTEGER DEFAULT 0, added_at TEXT);
        CREATE TABLE track_metadata (track_id TEXT PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,
            title TEXT, artist TEXT, album TEXT, genre TEXT, year INTEGER, source TEXT);
        CREATE TABLE track_analysis (track_id TEXT PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,
            band_rms_db TEXT, band_corr TEXT, band_transient_db TEXT, overall_rms_db REAL,
            overall_corr REAL, lra REAL DEFAULT 0);
        CREATE TABLE presets (id TEXT PRIMARY KEY, name TEXT, description TEXT, created_at TEXT);
        CREATE TABLE preset_tracks (preset_id TEXT REFERENCES presets(id) ON DELETE CASCADE,
            track_id TEXT REFERENCES tracks(id) ON DELETE CASCADE, PRIMARY KEY (preset_id, track_id));
        INSERT INTO tracks VALUES ('h1', '/music/a.mp3', 1234, '2025-05-05T00:00:00Z');
        INSERT INTO track_metadata VALUES ('h1', 'Song', 'Artist', NULL, 'rock', 1999, 'embedded_tags');
        INSERT INTO track_analysis VALUES ('h1', '[1,2,3,4,5,6,7]', '[1,1,1,1,1,1,1]', '[0,0,0,0,0,0,0]', -14.5, 0.9, 6.5);
        PRAGMA user_version = 1;
    )");
    pb::Database db(file.string());
    CHECK(db.schemaVersion() == 2);
    pb::SqliteTrackRepository repo(db);
    auto t = repo.find({"h1"});
    REQUIRE(t.has_value());
    CHECK(t->path == "/music/a.mp3");
    CHECK(t->fileSize == 1234);
    CHECK(t->metadata.artist == "Artist");
    CHECK(t->analysis.overallRmsDb == doctest::Approx(-14.5f));
    CHECK(t->analysis.lra == doctest::Approx(6.5f));
    CHECK(t->analysis.bandRmsDb[6] == doctest::Approx(7.f));
    CHECK(t->codec == pb::Codec::Unknown);
    CHECK(t->needsReanalysis);  // pre-v2 rows lack loudness/width
    CHECK_FALSE(t->analysis.integratedLufs.has_value());
    CHECK_FALSE(t->analysis.bandWidthDb[0].has_value());
}

TEST_CASE("unversioned_cpp_db_is_adopted") {
    TempDir dir;
    const auto file = dir.path / "v0.db";
    rawExec(file, "CREATE TABLE tracks (id TEXT PRIMARY KEY, path TEXT, added_at TEXT);"
                  "INSERT INTO tracks VALUES ('h', '/x.wav', 'now');");
    pb::Database db(file.string());
    CHECK(db.schemaVersion() == 2);
    pb::SqliteTrackRepository repo(db);
    CHECK(repo.find({"h"}).has_value());
}

TEST_CASE("migration_is_idempotent") {
    TempDir dir;
    const auto file = dir.path / "idem.db";
    {
        pb::Database db(file.string());
        pb::SqliteTrackRepository(db).save(baseTrack("h1"));
        pb::migrate(db);  // second run on an up-to-date db
        CHECK(db.schemaVersion() == 2);
    }
    pb::Database db(file.string());
    CHECK(db.schemaVersion() == 2);
    CHECK(pb::SqliteTrackRepository(db).find({"h1"}).has_value());
}

TEST_CASE("failed_migration_rolls_back") {
    pb::Database db(":memory:");
    auto migs = pb::builtinMigrations();
    migs.push_back({3, [](sqlite3* h) {
        sqlite3_exec(h, "ALTER TABLE tracks ADD COLUMN extra TEXT;", nullptr, nullptr, nullptr);
        throw std::runtime_error("boom");
    }});
    CHECK_THROWS_AS(pb::migrate(db, migs), std::runtime_error);
    CHECK(db.schemaVersion() == 2);
    CHECK_FALSE(hasColumn(db.handle(), "tracks", "extra"));
}

TEST_CASE("track_roundtrip_with_optional_fields_absent_and_present") {
    pb::Database db(":memory:");
    pb::SqliteTrackRepository repo(db);

    auto absent = baseTrack("absent");
    repo.save(absent);
    auto a = repo.find({"absent"});
    REQUIRE(a.has_value());
    CHECK_FALSE(a->analysis.integratedLufs.has_value());
    CHECK_FALSE(a->analysis.plrDb.has_value());
    CHECK_FALSE(a->analysis.truePeakDbtp.has_value());
    for (const auto& w : a->analysis.bandWidthDb) CHECK_FALSE(w.has_value());
    CHECK(a->codec == pb::Codec::Unknown);
    CHECK(a->durationSec == doctest::Approx(0.0));
    CHECK_FALSE(a->needsReanalysis);

    auto present = baseTrack("present");
    present.codec           = pb::Codec::Lossless;
    present.durationSec     = 215.25;
    present.needsReanalysis = true;
    present.analysis.integratedLufs = -9.5f;
    present.analysis.plrDb          = 7.25f;
    present.analysis.truePeakDbtp   = -0.5f;
    present.analysis.bandWidthDb[0] = -12.5f;
    present.analysis.bandWidthDb[3] = 1.5f;
    present.analysis.bandWidthDb[6] = -30.f;
    repo.save(present);
    auto p = repo.find({"present"});
    REQUIRE(p.has_value());
    CHECK(p->codec == pb::Codec::Lossless);
    CHECK(p->durationSec == doctest::Approx(215.25));
    CHECK(p->needsReanalysis);
    CHECK(*p->analysis.integratedLufs == doctest::Approx(-9.5f));
    CHECK(*p->analysis.plrDb == doctest::Approx(7.25f));
    CHECK(*p->analysis.truePeakDbtp == doctest::Approx(-0.5f));
    CHECK(*p->analysis.bandWidthDb[0] == doctest::Approx(-12.5f));
    CHECK_FALSE(p->analysis.bandWidthDb[1].has_value());
    CHECK(*p->analysis.bandWidthDb[3] == doctest::Approx(1.5f));
    CHECK(*p->analysis.bandWidthDb[6] == doctest::Approx(-30.f));

    // Lossy codec round trip.
    auto lossy = baseTrack("lossy");
    lossy.codec = pb::Codec::Lossy;
    repo.save(lossy);
    CHECK(repo.find({"lossy"})->codec == pb::Codec::Lossy);
}

TEST_CASE("legacy_python_schema_is_detected_and_refused") {
    TempDir dir;
    const auto file = dir.path / "py.db";
    rawExec(file, "CREATE TABLE tracks (id INTEGER PRIMARY KEY, file_path TEXT, title TEXT);");
    try {
        pb::Database db(file.string());
        FAIL("expected exception");
    } catch (const std::runtime_error& e) {
        CHECK(std::string(e.what()).find("ancienne base") != std::string::npos);
        CHECK(std::string(e.what()).find("import") != std::string::npos);
    }
}

TEST_CASE("codecFromPath classifies by extension") {
    using pb::Codec;
    CHECK(pb::codecFromPath("/a/b.flac") == Codec::Lossless);
    CHECK(pb::codecFromPath("x.WAV") == Codec::Lossless);
    CHECK(pb::codecFromPath("x.Aiff") == Codec::Lossless);
    CHECK(pb::codecFromPath("x.aif") == Codec::Lossless);
    CHECK(pb::codecFromPath("/a/b.mp3") == Codec::Lossy);
    CHECK(pb::codecFromPath("x.OGG") == Codec::Lossy);
    CHECK(pb::codecFromPath("/dir.flac/noext") == Codec::Unknown);
    CHECK(pb::codecFromPath("noext") == Codec::Unknown);
    CHECK(pb::codecFromPath("") == Codec::Unknown);
}

TEST_CASE("defaultPath uses userRoot and creates the directory") {
    TempDir dir;
    audioplugins::common::analysis::SpellboundDirs dirs;
    dirs.userRoot = dir.path / "nested" / "Spellbound";
    const auto p = pb::Database::defaultPath(dirs, dir.path / "no-legacy.db");
    CHECK(p == dirs.userRoot / "preset_builder.db");
    CHECK(fs::is_directory(dirs.userRoot));
    audioplugins::common::analysis::SpellboundDirs none;
    CHECK_THROWS_AS(pb::Database::defaultPath(none, dir.path / "no-legacy.db"), std::runtime_error);
}

TEST_CASE("optional band width round-trips floats exactly, independent of locale") {
    pb::Database db(":memory:");
    pb::SqliteTrackRepository repo(db);
    auto t = baseTrack("exact");
    t.analysis.bandWidthDb[0] = -12.3456789f;
    t.analysis.bandWidthDb[2] = 0.1f;
    t.analysis.bandWidthDb[5] = 123456.789f;

    const std::locale old = std::locale::global(std::locale::classic());
    try {  // comma-decimal locale, only if installed on this machine
        std::locale::global(std::locale("de_DE.UTF-8"));
    } catch (const std::runtime_error&) {}
    repo.save(t);
    auto r = repo.find({"exact"});
    std::locale::global(old);

    REQUIRE(r.has_value());
    CHECK(*r->analysis.bandWidthDb[0] == -12.3456789f);
    CHECK(*r->analysis.bandWidthDb[2] == 0.1f);
    CHECK(*r->analysis.bandWidthDb[5] == 123456.789f);
    CHECK_FALSE(r->analysis.bandWidthDb[1].has_value());
}

// ── C3: adoption of the pre-Spellbound C++ database ─────────────────────────

namespace {

std::string slurpFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// An unversioned (user_version 0) database as written by the C++ GUI on main.
void makeOldCppDb(const fs::path& file) {
    rawExec(file, R"SQL(
CREATE TABLE tracks (id TEXT PRIMARY KEY, path TEXT, added_at TEXT, file_size INTEGER DEFAULT 0);
CREATE TABLE track_metadata (track_id TEXT PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,
  title TEXT, artist TEXT, album TEXT, genre TEXT, year INTEGER, source TEXT);
CREATE TABLE track_analysis (track_id TEXT PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,
  band_rms_db TEXT, band_corr TEXT, band_transient_db TEXT, overall_rms_db REAL, overall_corr REAL,
  lra REAL DEFAULT 0);
CREATE TABLE presets (id TEXT PRIMARY KEY, name TEXT, description TEXT, created_at TEXT);
CREATE TABLE preset_tracks (preset_id TEXT REFERENCES presets(id) ON DELETE CASCADE,
  track_id TEXT REFERENCES tracks(id) ON DELETE CASCADE, PRIMARY KEY (preset_id, track_id));
INSERT INTO tracks VALUES ('h1','/m/a.flac','2025-01-01',10),('h2','/m/b.mp3','2025-01-02',20);
INSERT INTO track_metadata VALUES ('h1','A','X',NULL,NULL,NULL,'embedded_tags');
INSERT INTO track_analysis VALUES ('h1','[-8.85168,-13.7797,-20.1695,-17.5441,-20.4461,-20.1642,-36.4443]',
  '[1,1,1,1,1,1,1]','[1,2,3,4,5,6,7]',-12.5,0.9,4.5);
INSERT INTO presets VALUES ('p1','Mine','','2025-02-01');
INSERT INTO preset_tracks VALUES ('p1','h1'),('p1','h2');
)SQL");
}

audioplugins::common::analysis::SpellboundDirs dirsAt(const fs::path& root) {
    audioplugins::common::analysis::SpellboundDirs d;
    d.userRoot = root;
    return d;
}

} // namespace

TEST_CASE("old C++ database is adopted once, source untouched") {
    TempDir dir;
    const auto old = dir.path / "config" / "MasterTweak" / "preset_builder.db";
    fs::create_directories(old.parent_path());
    makeOldCppDb(old);
    const auto before = slurpFile(old);

    const auto p = pb::Database::defaultPath(dirsAt(dir.path / "spellbound"), old);
    REQUIRE(fs::exists(p));
    CHECK(slurpFile(old) == before);
    {
        pb::Database db(p.string());
        CHECK(db.schemaVersion() == pb::latestSchemaVersion());
        pb::SqliteTrackRepository tracks(db);
        pb::SqlitePresetRepository presets(db);
        REQUIRE(tracks.search({}).size() == 2);
        CHECK(tracks.find({"h1"})->needsReanalysis);
        CHECK(tracks.find({"h1"})->analysis.bandRmsDb[0] == doctest::Approx(-8.85168f));
        REQUIRE(presets.find({"p1"}).has_value());
        CHECK(presets.find({"p1"})->trackIds.size() == 2);
        tracks.remove({"h2"});  // later edit in the new DB
    }
    CHECK(slurpFile(old) == before);

    // Second resolution: the new DB exists, nothing is re-adopted.
    const auto p2 = pb::Database::defaultPath(dirsAt(dir.path / "spellbound"), old);
    CHECK(p2 == p);
    pb::Database db(p2.string());
    CHECK(pb::SqliteTrackRepository(db).search({}).size() == 1);
    CHECK(slurpFile(old) == before);
}

TEST_CASE("adoption never overwrites an existing new database") {
    TempDir dir;
    const auto old = dir.path / "old.db";
    makeOldCppDb(old);
    const auto root = dir.path / "spellbound";
    fs::create_directories(root);
    {
        pb::Database fresh((root / "preset_builder.db").string());
        pb::Track t; t.id.hash = "native"; t.path = "/n.wav";
        pb::SqliteTrackRepository(fresh).save(t);
    }
    const auto p = pb::Database::defaultPath(dirsAt(root), old);
    pb::Database db(p.string());
    pb::SqliteTrackRepository tracks(db);
    CHECK(tracks.search({}).size() == 1);
    CHECK(tracks.find({"native"}).has_value());
}

TEST_CASE("absent old database yields a fresh one") {
    TempDir dir;
    const auto p = pb::Database::defaultPath(dirsAt(dir.path / "sb"), dir.path / "nope.db");
    CHECK_FALSE(fs::exists(dir.path / "nope.db"));
    pb::Database db(p.string());
    CHECK(pb::SqliteTrackRepository(db).search({}).empty());
}

TEST_CASE("legacy C++ database path follows XDG_CONFIG_HOME, then HOME") {
    CHECK(pb::Database::legacyCppDbPath("/x/cfg", "/home/u") ==
          fs::path("/x/cfg/MasterTweak/preset_builder.db"));
    CHECK(pb::Database::legacyCppDbPath("", "/home/u") ==
          fs::path("/home/u/.config/MasterTweak/preset_builder.db"));
    CHECK(pb::Database::legacyCppDbPath(nullptr, "/home/u") ==
          fs::path("/home/u/.config/MasterTweak/preset_builder.db"));
    CHECK(pb::Database::legacyCppDbPath(nullptr, nullptr).empty());
}
