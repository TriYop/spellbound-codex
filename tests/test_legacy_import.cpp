#include "preset_builder/adapters/database.hpp"
#include "preset_builder/adapters/sqlite_preset_repository.hpp"
#include "preset_builder/adapters/sqlite_track_repository.hpp"
#include "preset_builder/services/legacy_import_service.hpp"
#include "legacy_fixture.hpp"

#include <doctest.h>
#include <sqlite3.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace fs = std::filesystem;

namespace {

using legacyfx::TempDir;
using legacyfx::rawExec;
using legacyfx::makeLegacy;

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

TEST_CASE("legacy import: second run is refused without force") {
    TempDir d; const auto src = d.path / "legacy.db"; makeLegacy(src);
    Target t;
    REQUIRE(t.svc.import(src.string(), t.tracks, t.presets).error.empty());
    CHECK(pb::LegacyImportService::alreadyImported(t.presets));
    const auto r = t.svc.import(src.string(), t.tracks, t.presets);
    CHECK(r.alreadyImported);
    CHECK_FALSE(r.error.empty());
    CHECK(r.tracks == 0);
    CHECK(t.presets.listAll().size() == 1);
    CHECK(t.presets.listAll()[0].trackIds.size() == 2);
}

TEST_CASE("legacy import: nothing imported yet is not alreadyImported") {
    Target t;
    pb::Preset native; native.id.uuid = "native-1"; native.name = "Mine";
    t.presets.save(native);
    CHECK_FALSE(pb::LegacyImportService::alreadyImported(t.presets));
}

TEST_CASE("legacy import: forced re-run adds nothing and keeps later edits") {
    TempDir d; const auto src = d.path / "legacy.db"; makeLegacy(src);
    Target t;
    REQUIRE(t.svc.import(src.string(), t.tracks, t.presets).error.empty());

    // Later edits: rename the preset, drop hashB from it, delete track hashC,
    // and supersede-like move hashA -> a native lossless track.
    auto p = *t.presets.find({"legacy-1"});
    p.name = "Renamed";
    p.trackIds = {{"hashA"}};
    t.presets.save(p);
    t.tracks.remove({"hashC"});
    pb::Track flac; flac.id.hash = "native-flac"; flac.path = "/n/a.flac";
    t.tracks.save(flac);
    t.presets.replaceTrackInPresets({"hashA"}, {"native-flac"});
    t.tracks.remove({"hashA"});

    const auto r = t.svc.import(src.string(), t.tracks, t.presets, {}, /*force=*/true);
    CHECK(r.error.empty());
    CHECK(r.tracks == 0);
    CHECK(r.presets == 0);
    CHECK(r.links == 0);
    const auto after = *t.presets.find({"legacy-1"});
    CHECK(after.name == "Renamed");
    REQUIRE(after.trackIds.size() == 1);
    CHECK(after.trackIds[0].hash == "native-flac");
    CHECK_FALSE(t.tracks.find({"hashA"}).has_value());
    CHECK_FALSE(t.tracks.find({"hashC"}).has_value());
}

TEST_CASE("legacy import: forced re-run adds a legacy preset not yet imported") {
    TempDir d; const auto src = d.path / "legacy.db"; makeLegacy(src);
    Target t;
    REQUIRE(t.svc.import(src.string(), t.tracks, t.presets).error.empty());
    rawExec(src, "INSERT INTO tracks(id,file_path,file_hash) VALUES (7,'/m/n.wav','hashN');"
                 "INSERT INTO presets(id,name) VALUES (2,'New ref');"
                 "INSERT INTO preset_tracks VALUES (2,7),(2,2);");
    const auto r = t.svc.import(src.string(), t.tracks, t.presets, {}, true);
    CHECK(r.error.empty());
    CHECK(r.presets == 1);
    CHECK(r.links == 2);
    CHECK(r.tracks == 1);
    REQUIRE(t.presets.find({"legacy-2"}).has_value());
    CHECK(t.presets.find({"legacy-2"})->trackIds.size() == 2);
    CHECK(t.presets.find({"legacy-1"})->trackIds.size() == 2);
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

TEST_CASE("legacy import: decimals parse exactly under a comma-decimal locale") {
    TempDir d; const auto src = d.path / "legacy.db"; makeLegacy(src);
    rawExec(src, "UPDATE track_analysis SET band_rms_db = '[-23.43, 0.65, -18.4, -23.62, -25.27, "
                 "-32.43, -43.57]', band_correlation = '[0.5, 0.25, 0.125, 1, 0.9, 0.8, 0.7]',"
                 " overall_rms_db = -18.25 WHERE track_id = 1;");
    legacyfx::CommaLocale loc;
    if (!loc.active) MESSAGE("no comma-decimal locale installed: locale part skipped");
    Target t;
    const auto r = t.svc.import(src.string(), t.tracks, t.presets);
    REQUIRE(r.error.empty());
    const auto a = t.tracks.find({"hashA"});
    REQUIRE(a.has_value());
    CHECK(a->analysis.bandRmsDb[0] == -23.43f);
    CHECK(a->analysis.bandRmsDb[1] == 0.65f);
    CHECK(a->analysis.bandRmsDb[6] == -43.57f);
    CHECK(a->analysis.bandCorr[2] == 0.125f);
    CHECK(a->analysis.overallRmsDb == -18.25f);
}

TEST_CASE("legacy import: file_size is kept when the source has a valid one") {
    TempDir d; const auto src = d.path / "legacy.db"; makeLegacy(src);
    rawExec(src, "ALTER TABLE tracks ADD COLUMN file_size INTEGER DEFAULT 0;"
                 "UPDATE tracks SET file_size = 4321 WHERE id = 1;"
                 "UPDATE tracks SET file_size = NULL WHERE id = 2;"
                 "UPDATE tracks SET file_size = -5 WHERE id = 3;");
    Target t;
    REQUIRE(t.svc.import(src.string(), t.tracks, t.presets).error.empty());
    CHECK(t.tracks.find({"hashA"})->fileSize == 4321);
    CHECK(t.tracks.find({"hashB"})->fileSize == 0);
    CHECK(t.tracks.find({"hashC"})->fileSize == 0);
}
