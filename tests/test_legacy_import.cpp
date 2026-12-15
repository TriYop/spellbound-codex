#include "preset_builder/adapters/database.hpp"
#include "preset_builder/adapters/sqlite_preset_repository.hpp"
#include "preset_builder/adapters/sqlite_track_repository.hpp"
#include "preset_builder/services/legacy_import_service.hpp"

#include <doctest.h>
#include <sqlite3.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace fs = std::filesystem;

namespace {

struct TempDir {
    fs::path path;
    TempDir() {
        static int n = 0;
        path = fs::temp_directory_path() /
               ("mt_legacy_test_" + std::to_string(static_cast<long>(::getpid())) + "_" + std::to_string(n++));
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempDir() { std::error_code ec; fs::remove_all(path, ec); }
};

void rawExec(const fs::path& file, const std::string& sql) {
    sqlite3* db = nullptr;
    REQUIRE(sqlite3_open(file.string().c_str(), &db) == SQLITE_OK);
    char* err = nullptr;
    const int rc = sqlite3_exec(db, sql.c_str(), nullptr, nullptr, &err);
    if (err) sqlite3_free(err);
    sqlite3_close(db);
    REQUIRE(rc == SQLITE_OK);
}

// Builds a database with the old Python preset-builder schema:
// 3 tracks (flac, mp3, no hash), 1 preset, 2 links.
void makeLegacy(const fs::path& file, bool withNoHashTrack = false) {
    rawExec(file, R"SQL(
CREATE TABLE tracks (id INTEGER PRIMARY KEY, file_path TEXT NOT NULL UNIQUE, file_hash TEXT,
  duration_s REAL, sample_rate INTEGER, channels INTEGER, added_at TEXT DEFAULT (datetime('now')),
  analyzed_at TEXT);
CREATE TABLE track_metadata (track_id INTEGER PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,
  title TEXT, artist TEXT, album TEXT, year INTEGER, genre TEXT, mood TEXT, source TEXT,
  mb_recording_id TEXT, updated_at TEXT DEFAULT (datetime('now')));
CREATE TABLE track_analysis (track_id INTEGER PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,
  band_rms_db TEXT NOT NULL, band_correlation TEXT NOT NULL, band_transient_db TEXT NOT NULL,
  overall_rms_db REAL NOT NULL, overall_correlation REAL NOT NULL, analyzed_at TEXT DEFAULT (datetime('now')));
CREATE TABLE presets (id INTEGER PRIMARY KEY, name TEXT NOT NULL UNIQUE, description TEXT,
  xml_path TEXT, track_count INTEGER, created_at TEXT DEFAULT (datetime('now')));
CREATE TABLE preset_tracks (preset_id INTEGER REFERENCES presets(id) ON DELETE CASCADE,
  track_id INTEGER REFERENCES tracks(id) ON DELETE CASCADE, PRIMARY KEY (preset_id, track_id));
INSERT INTO tracks(id,file_path,file_hash,duration_s,added_at) VALUES
  (1,'/m/a.flac','hashA',200.5,'2024-01-01 10:00:00'),
  (2,'/m/b.mp3','hashB',180.0,'2024-01-02 10:00:00'),
  (3,'/m/c.ogg','hashC',90.0,'2024-01-03 10:00:00');
INSERT INTO track_metadata(track_id,title,artist,genre,source) VALUES (1,'Song A','Artist A','Rock','embedded_tags');
INSERT INTO track_analysis VALUES (1,'[-20,-21,-22,-23,-24,-25,-26]','[1,0.9,0.8,0.7,0.6,0.5,0.4]',
  '[10,11,12,13,14,15,16]',-18.5,0.95,datetime('now'));
INSERT INTO presets(id,name,description) VALUES (1,'Rock ref','legacy preset');
INSERT INTO preset_tracks VALUES (1,1),(1,2);
)SQL");
    if (withNoHashTrack)
        rawExec(file, "INSERT INTO tracks(id,file_path,file_hash) VALUES (4,'/m/d.wav',NULL),(5,'/m/e.wav','');");
}

std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

struct Target {
    pb::Database           db{":memory:"};
    pb::SqliteTrackRepository  tracks{db};
    pb::SqlitePresetRepository presets{db};
    pb::LegacyImportService    svc{db};
};

} // namespace

TEST_CASE("legacy import: imports tracks, presets and links") {
    TempDir d; const auto src = d.path / "legacy.db"; makeLegacy(src);
    Target t;
    const auto r = t.svc.import(src.string(), t.tracks, t.presets);
    CHECK(r.error.empty());
    CHECK(r.tracks == 3);
    CHECK(r.presets == 1);
    CHECK(r.links == 2);
    CHECK(r.skippedDuplicates == 0);

    const auto a = t.tracks.find({"hashA"});
    REQUIRE(a.has_value());
    CHECK(a->path == "/m/a.flac");
    CHECK(a->durationSec == doctest::Approx(200.5));
    CHECK(a->metadata.title == "Song A");
    CHECK(a->analysis.bandRmsDb[0] == doctest::Approx(-20.f));
    CHECK(a->analysis.bandCorr[6] == doctest::Approx(0.4f));
    CHECK(a->analysis.bandTransientDb[2] == doctest::Approx(12.f));
    CHECK(a->analysis.overallRmsDb == doctest::Approx(-18.5f));
    CHECK_FALSE(a->analysis.integratedLufs.has_value());

    const auto ps = t.presets.listAll();
    REQUIRE(ps.size() == 1);
    CHECK(ps[0].name == "Rock ref");
    CHECK(ps[0].trackIds.size() == 2);
}

TEST_CASE("legacy import: imported tracks need reanalysis") {
    TempDir d; const auto src = d.path / "legacy.db"; makeLegacy(src);
    Target t;
    t.svc.import(src.string(), t.tracks, t.presets);
    for (const char* h : {"hashA", "hashB", "hashC"}) {
        const auto tr = t.tracks.find({h});
        REQUIRE(tr.has_value());
        CHECK(tr->needsReanalysis);
    }
}

TEST_CASE("legacy import: twice is idempotent") {
    TempDir d; const auto src = d.path / "legacy.db"; makeLegacy(src);
    Target t;
    t.svc.import(src.string(), t.tracks, t.presets);
    const auto r = t.svc.import(src.string(), t.tracks, t.presets);
    CHECK(r.error.empty());
    CHECK(r.tracks == 0);
    CHECK(r.skippedDuplicates == 3);
    CHECK(r.presets == 0);
    CHECK(r.links == 0);
    CHECK(t.presets.listAll().size() == 1);
    CHECK(t.presets.listAll()[0].trackIds.size() == 2);
}

TEST_CASE("legacy import: source file is unchanged") {
    TempDir d; const auto src = d.path / "legacy.db"; makeLegacy(src);
    const auto before = slurp(src);
    Target t;
    t.svc.import(src.string(), t.tracks, t.presets);
    CHECK(slurp(src) == before);
    CHECK(fs::exists(src));
}

TEST_CASE("legacy import: missing source returns error and leaves target intact") {
    TempDir d;
    Target t;
    pb::Track existing; existing.id.hash = "keep"; existing.path = "/x/keep.wav";
    t.tracks.save(existing);
    const auto r = t.svc.import((d.path / "nope.db").string(), t.tracks, t.presets);
    CHECK_FALSE(r.error.empty());
    CHECK(r.tracks == 0);
    CHECK_FALSE(fs::exists(d.path / "nope.db"));
    CHECK(t.tracks.search({}).size() == 1);
}

TEST_CASE("legacy import: corrupt source returns error") {
    TempDir d; const auto src = d.path / "bad.db";
    { std::ofstream f(src, std::ios::binary); f << std::string(4096, 'x'); }
    Target t;
    const auto r = t.svc.import(src.string(), t.tracks, t.presets);
    CHECK_FALSE(r.error.empty());
    CHECK(t.tracks.search({}).empty());
}

TEST_CASE("legacy import: codec inferred from extension") {
    TempDir d; const auto src = d.path / "legacy.db"; makeLegacy(src);
    Target t;
    t.svc.import(src.string(), t.tracks, t.presets);
    CHECK(t.tracks.find({"hashA"})->codec == pb::Codec::Lossless);
    CHECK(t.tracks.find({"hashB"})->codec == pb::Codec::Lossy);
    CHECK(t.tracks.find({"hashC"})->codec == pb::Codec::Lossy);
}

TEST_CASE("legacy import: track without hash is skipped and counted") {
    TempDir d; const auto src = d.path / "legacy.db"; makeLegacy(src, true);
    Target t;
    const auto r = t.svc.import(src.string(), t.tracks, t.presets);
    CHECK(r.error.empty());
    CHECK(r.tracks == 3);
    CHECK(r.skippedNoHash == 2);
    CHECK(t.tracks.search({}).size() == 3);
}

TEST_CASE("legacy import: progress reported every 100 tracks") {
    TempDir d; const auto src = d.path / "legacy.db"; makeLegacy(src);
    std::string sql = "BEGIN;";
    for (int i = 10; i < 260; ++i)
        sql += "INSERT INTO tracks(id,file_path,file_hash) VALUES (" + std::to_string(i) +
               ",'/m/t" + std::to_string(i) + ".wav','h" + std::to_string(i) + "');";
    rawExec(src, sql + "COMMIT;");
    Target t;
    std::vector<int> calls;
    const auto r = t.svc.import(src.string(), t.tracks, t.presets, [&](int n) { calls.push_back(n); });
    CHECK(r.tracks == 253);
    CHECK(calls == std::vector<int>{100, 200});
}

TEST_CASE("legacy import: failure mid-import rolls back every track") {
    TempDir d; const auto src = d.path / "legacy.db"; makeLegacy(src);
    rawExec(src, "DROP TABLE preset_tracks; DROP TABLE presets;");
    Target t;
    const auto r = t.svc.import(src.string(), t.tracks, t.presets);
    CHECK_FALSE(r.error.empty());
    CHECK(r.tracks == 0);
    CHECK(t.tracks.search({}).empty());
}

TEST_CASE("legacy import: preset name collision aborts and rolls back") {
    TempDir d; const auto src = d.path / "legacy.db"; makeLegacy(src);
    Target t;
    pb::Preset other; other.id.uuid = "native-1"; other.name = "Rock ref";
    t.presets.save(other);
    const auto r = t.svc.import(src.string(), t.tracks, t.presets);
    CHECK(r.error.find("Rock ref") != std::string::npos);
    CHECK(t.tracks.search({}).empty());
    REQUIRE(t.presets.listAll().size() == 1);
    CHECK(t.presets.listAll()[0].id.uuid == "native-1");
}
