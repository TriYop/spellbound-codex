#include "library_commands.hpp"
#include "legacy_fixture.hpp"

#include "mastertweak/io.hpp"
#include "preset_builder/adapters/database.hpp"
#include "preset_builder/adapters/sqlite_track_repository.hpp"
#include "preset_builder/services/reanalysis_service.hpp"
#include "preset_builder/services/sha256_file.hpp"
#include "preset_builder/services/supersede_service.hpp"

#include <doctest.h>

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
    pb::Track loss = lossy; loss.id.hash = "f"; loss.path = "/m/a.flac"; loss.codec = pb::Codec::Lossless;
    repo.save(lossy); repo.save(loss);
    const auto pairs = pb::SupersedeService{}.findAllPairs(repo);
    REQUIRE(pairs.size() == 1);
    CHECK(pairs[0].oldLossy.id.hash == "l");
    CHECK(pairs[0].newLossless.id.hash == "f");
}
