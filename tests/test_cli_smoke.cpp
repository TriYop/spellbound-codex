#include "cli_app.hpp"
#include "library_commands.hpp"
#include "legacy_fixture.hpp"

#include "mastertweak/io.hpp"
#include "preset_builder/adapters/database.hpp"
#include "preset_builder/adapters/sqlite_track_repository.hpp"
#include "preset_builder/services/reanalysis_service.hpp"
#include "preset_builder/services/sha256_file.hpp"
#include "preset_builder/services/reanalysis_summary.hpp"
#include "preset_builder/services/supersede_service.hpp"

#include <doctest.h>

#include <fstream>
#include <vector>

#include <atomic>
#include <cmath>
#include <set>
#include <sstream>
#include <thread>

using legacyfx::TempDir;
namespace fs = std::filesystem;

namespace {

std::string writeWav(const fs::path& file) {
    mt::AudioFile a;
    a.numChannels = 2; a.sampleRate = 44100; a.numFrames = 44100; a.bitDepth = 16;
    a.samples.assign(2, std::vector<float>(44100));
    for (int i = 0; i < 44100; ++i)
        a.samples[0][static_cast<size_t>(i)] = a.samples[1][static_cast<size_t>(i)] =
            0.3f * std::sin(6.2831853f * 440.f * static_cast<float>(i) / 44100.f);
    mt::WriteOptions o; o.bitDepth = 16;
    std::string err;
    REQUIRE_MESSAGE(mt::writeAudioFile(file.string(), a, o, &err), err);
    return file.string();
}

void addTrack(const std::string& db, pb::Track t) {
    pb::Database d(db);
    pb::SqliteTrackRepository repo(d);
    repo.save(t);
}

} // namespace

TEST_CASE("cli_import_legacy_reports_counts") {
    TempDir d;
    legacyfx::makeLegacy(d.path / "legacy.db");
    std::ostringstream out, err;
    const int rc = mtcli::importLegacy((d.path / "new.db").string(),
                                       (d.path / "legacy.db").string(), out, err);
    CHECK(rc == mtcli::kExitOk);
    CHECK(out.str().find("3 pistes") != std::string::npos);
    CHECK(out.str().find("1 preset") != std::string::npos);
}

TEST_CASE("cli_import_legacy_missing_source_is_error") {
    TempDir d;
    std::ostringstream out, err;
    CHECK(mtcli::importLegacy((d.path / "new.db").string(),
                              (d.path / "nope.db").string(), out, err) == mtcli::kExitError);
    CHECK_FALSE(err.str().empty());
}

TEST_CASE("cli_reanalyse_exit_code_2_when_pending_remains") {
    TempDir d;
    legacyfx::makeLegacy(d.path / "legacy.db");  // audio files do not exist
    const auto db = (d.path / "new.db").string();
    std::ostringstream o1, e1;
    REQUIRE(mtcli::importLegacy(db, (d.path / "legacy.db").string(), o1, e1) == 0);
    std::ostringstream out, err;
    CHECK(mtcli::reanalyse(db, 1, out, err) == mtcli::kExitPending);
    CHECK(out.str().find("/m/a.flac") != std::string::npos);
}

TEST_CASE("cli_reanalyse_caps_long_path_lists") {
    TempDir d;
    const auto db = (d.path / "new.db").string();
    for (int i = 0; i < 25; ++i) {
        pb::Track t; t.id.hash = "h" + std::to_string(i);
        t.path = "/gone/t" + std::to_string(i) + ".wav"; t.needsReanalysis = true;
        addTrack(db, t);
    }
    std::ostringstream out, err;
    CHECK(mtcli::reanalyse(db, 0, out, err) == mtcli::kExitPending);
    CHECK(out.str().find("5 autres") != std::string::npos);
}

TEST_CASE("cli_reanalyse_exit_0_when_all_done") {
    TempDir d;
    const auto db = (d.path / "new.db").string();
    const auto wav = writeWav(d.path / "a.wav");
    pb::Track t; t.id.hash = pb::sha256File(wav); t.path = wav; t.needsReanalysis = true;
    addTrack(db, t);
    std::ostringstream out, err;
    CHECK(mtcli::reanalyse(db, 2, out, err) == mtcli::kExitOk);
    CHECK(out.str().find("1 piste") != std::string::npos);
}

TEST_CASE("cli_supersede_list_prints_pairs_read_only") {
    TempDir d;
    const auto db = (d.path / "new.db").string();
    pb::Track lossy; lossy.id.hash = "l"; lossy.path = "/m/a.mp3"; lossy.codec = pb::Codec::Lossy;
    lossy.metadata.title = "Song"; lossy.metadata.artist = "Art"; lossy.durationSec = 100;
    lossy.metadata.source = pb::MetadataSource::embedded_tags;
    pb::Track loss = lossy; loss.id.hash = "f"; loss.path = "/m/a.flac"; loss.codec = pb::Codec::Lossless;
    addTrack(db, lossy); addTrack(db, loss);
    std::ostringstream out, err;
    CHECK(mtcli::supersedeList(db, out, err) == mtcli::kExitOk);
    CHECK(out.str().find("/m/a.mp3 \xE2\x86\x92 /m/a.flac") != std::string::npos);
    pb::Database d2(db); pb::SqliteTrackRepository r(d2);
    CHECK(r.search({}).size() == 2);
}

TEST_CASE("reanalysis_jobs_one_runs_on_a_single_thread") {
    TempDir d;
    pb::Database db(":memory:");
    pb::SqliteTrackRepository repo(db);
    const auto wav = writeWav(d.path / "a.wav");
    for (int i = 0; i < 4; ++i) {
        const auto p = d.path / ("c" + std::to_string(i) + ".wav");
        fs::copy_file(wav, p);
        pb::Track t; t.id.hash = pb::sha256File(p.string()); t.path = p.string();
        t.needsReanalysis = true;
        t.id.hash += std::to_string(i);  // distinct ids; hash mismatch is fine here
        repo.save(t);
    }
    std::set<std::thread::id> ids;
    std::atomic<bool> noCancel{false};
    pb::ReanalysisService{}.run(repo, [&](int, int) { ids.insert(std::this_thread::get_id()); },
                                noCancel, 1);
    CHECK(ids.size() == 1);
}

TEST_CASE("supersede_find_all_pairs_pairs_lossy_twin_with_lossless") {
    pb::Database db(":memory:");
    pb::SqliteTrackRepository repo(db);
    pb::Track lossy; lossy.id.hash = "l"; lossy.path = "/m/a.mp3"; lossy.codec = pb::Codec::Lossy;
    lossy.metadata.title = "S"; lossy.metadata.artist = "A"; lossy.durationSec = 50;
    lossy.metadata.source = pb::MetadataSource::embedded_tags;
    pb::Track loss = lossy; loss.id.hash = "f"; loss.path = "/m/a.flac"; loss.codec = pb::Codec::Lossless;
    repo.save(lossy); repo.save(loss);
    const auto pairs = pb::SupersedeService{}.findAllPairs(repo);
    REQUIRE(pairs.size() == 1);
    CHECK(pairs[0].oldLossy.id.hash == "l");
    CHECK(pairs[0].newLossless.id.hash == "f");
}

// ── Whole-application wiring (mtcli::runMain) ───────────────────────────────

namespace {

struct Run { int rc; std::string out, err; };

// Never touches the real HOME: library commands use `db`.
Run runCli(std::vector<std::string> args, const std::string& db) {
    args.insert(args.begin(), "mastertweak");
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(a.data());
    std::ostringstream out, err;
    const int rc = mtcli::runMain(static_cast<int>(argv.size()), argv.data(), out, err, db);
    return {rc, out.str(), err.str()};
}

std::string writePresetXml(const fs::path& file) {
    std::ofstream(file) << R"(<?xml version="1.0" encoding="UTF-8"?>
<MixAdvicePreset name="T" description="d">
    <BandRmsDb       sub="-30" lows="-20" lomid="-16" mids="-16" himid="-18" highs="-22" air="-30"/>
    <BandMinCorr     sub="0.75" lows="0.65" lomid="0.52" mids="0.48" himid="0.42" highs="0.32" air="0.25"/>
    <BandTransientDb sub="6"   lows="14"  lomid="14"  mids="14"  himid="18"  highs="16"  air="12"/>
    <Overall         rmsDb="-12" minCorr="0.48"/>
</MixAdvicePreset>
)";
    return file.string();
}

} // namespace

TEST_CASE("cli_app_classic_invocation_still_parses") {
    TempDir d;
    const auto wav = writeWav(d.path / "in.wav");
    const auto xml = writePresetXml(d.path / "p.xml");
    const auto r = runCli({"--preset", xml, "--analyze-only", wav}, (d.path / "db").string());
    CHECK(r.rc == 0);
    CHECK_FALSE(fs::exists(d.path / "db"));  // library DB untouched by classic mode
}

TEST_CASE("cli_app_missing_preset_is_a_clear_error_exit_1") {
    TempDir d;
    const auto wav = writeWav(d.path / "in.wav");
    const auto r = runCli({wav}, (d.path / "db").string());
    CHECK(r.rc == 1);
    CHECK(r.err.find("--preset is required") != std::string::npos);
}

TEST_CASE("cli_app_library_subcommands_are_recognised_without_preset") {
    TempDir d;
    const auto db = (d.path / "db").string();
    auto r = runCli({"library", "supersede", "--list"}, db);
    CHECK(r.rc == 0);
    CHECK(r.out.find("Aucun remplacement") != std::string::npos);
    r = runCli({"library", "reanalyse", "--jobs", "2"}, db);
    CHECK(r.rc == 0);
    legacyfx::makeLegacy(d.path / "legacy.db");
    r = runCli({"library", "import-legacy", "--from", (d.path / "legacy.db").string()}, db);
    CHECK(r.rc == 0);
    CHECK(r.out.find("3 pistes") != std::string::npos);
    r = runCli({"library", "reanalyse"}, db);
    CHECK(r.rc == mtcli::kExitPending);  // legacy audio files do not exist
}

TEST_CASE("cli_app_rejects_bad_jobs_and_bare_supersede") {
    TempDir d;
    const auto db = (d.path / "db").string();
    CHECK(runCli({"library", "reanalyse", "--jobs", "0"}, db).rc != 0);
    CHECK(runCli({"library", "reanalyse", "--jobs", "abc"}, db).rc != 0);
    CHECK(runCli({"library", "supersede"}, db).rc != 0);
    CHECK(runCli({"library"}, db).rc != 0);
}

TEST_CASE("cli_app_help_works") {
    const auto r = runCli({"--help"}, "unused");
    CHECK(r.rc == 0);
    CHECK(r.out.find("library") != std::string::npos);
}

TEST_CASE("supersede_find_all_pairs_one_pair_per_lossy_track") {
    pb::Database db(":memory:");
    pb::SqliteTrackRepository repo(db);
    pb::Track lossy; lossy.id.hash = "l"; lossy.path = "/m/a.mp3"; lossy.codec = pb::Codec::Lossy;
    lossy.metadata.title = "S"; lossy.metadata.artist = "A"; lossy.durationSec = 50;
    lossy.metadata.source = pb::MetadataSource::embedded_tags;
    pb::Track f1 = lossy; f1.id.hash = "f2"; f1.path = "/m/a2.flac"; f1.codec = pb::Codec::Lossless;
    pb::Track f2 = f1;    f2.id.hash = "f1"; f2.path = "/m/a1.flac";
    repo.save(lossy); repo.save(f1); repo.save(f2);
    const auto pairs = pb::SupersedeService{}.findAllPairs(repo);
    REQUIRE(pairs.size() == 1);
    CHECK(pairs[0].oldLossy.id.hash == "l");
    CHECK(pairs[0].newLossless.id.hash == "f1");  // deterministic: smallest hash
}

TEST_CASE("reanalysis_summary_reports_pending_and_caps_lists") {
    pb::ReanalysisReport r;
    r.done = 1; r.missingFile = 25;
    for (int i = 0; i < 25; ++i) r.missingPaths.push_back("/x/" + std::to_string(i));
    const auto text = pb::summarize(r);
    CHECK(text.find("1 piste traitée,") != std::string::npos);
    CHECK(text.find("25 pistes restent en attente") != std::string::npos);
    CHECK(text.find("5 autres") != std::string::npos);
    CHECK(text.find("/x/19") != std::string::npos);
    CHECK(text.find("/x/20") == std::string::npos);
}

TEST_CASE("cli_import_legacy_second_run_refused_unless_forced") {
    TempDir d;
    legacyfx::makeLegacy(d.path / "legacy.db");
    const auto db = (d.path / "new.db").string();
    const auto legacy = (d.path / "legacy.db").string();
    std::ostringstream o1, e1;
    REQUIRE(mtcli::importLegacy(db, legacy, o1, e1) == mtcli::kExitOk);
    std::ostringstream o2, e2;
    CHECK(mtcli::importLegacy(db, legacy, o2, e2) == mtcli::kExitError);
    CHECK(e2.str().find("--force") != std::string::npos);
    std::ostringstream o3, e3;
    CHECK(mtcli::importLegacy(db, legacy, o3, e3, /*force=*/true) == mtcli::kExitOk);
    CHECK(runCli({"library", "import-legacy", "--from", legacy}, db).rc == mtcli::kExitError);
    CHECK(runCli({"library", "import-legacy", "--from", legacy, "--force"}, db).rc == mtcli::kExitOk);
}
