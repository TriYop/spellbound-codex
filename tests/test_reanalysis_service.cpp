#include "preset_builder/adapters/database.hpp"
#include "preset_builder/adapters/sqlite_preset_repository.hpp"
#include "preset_builder/adapters/sqlite_track_repository.hpp"
#include "preset_builder/services/reanalysis_service.hpp"
#include "preset_builder/services/sha256_file.hpp"

#include "mastertweak/io.hpp"

#include <doctest.h>
#include <unistd.h>

#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;
using namespace pb;

namespace {

struct TempDir {
    fs::path path;
    TempDir() {
        static int n = 0;
        path = fs::temp_directory_path() /
               ("mt_reanalysis_test_" + std::to_string(static_cast<long>(::getpid())) + "_" + std::to_string(n++));
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempDir() { std::error_code ec; fs::remove_all(path, ec); }
};

// Stereo 44.1 kHz sine, `seconds` long; distinct freq => distinct bytes/hash.
std::string writeWav(const fs::path& file, float freq, double seconds = 1.0) {
    mt::AudioFile a;
    a.numChannels = 2;
    a.sampleRate  = 44100;
    a.numFrames   = static_cast<int>(seconds * a.sampleRate);
    a.bitDepth    = 16;
    a.samples.assign(2, std::vector<float>(static_cast<size_t>(a.numFrames)));
    for (int i = 0; i < a.numFrames; ++i) {
        const float v = 0.3f * std::sin(6.2831853f * freq * static_cast<float>(i) / 44100.f);
        a.samples[0][static_cast<size_t>(i)] = v;
        a.samples[1][static_cast<size_t>(i)] = 0.8f * v;
    }
    mt::WriteOptions o; o.bitDepth = 16;
    std::string err;
    REQUIRE_MESSAGE(mt::writeAudioFile(file.string(), a, o, &err), err);
    return file.string();
}

Track pendingTrack(const std::string& path) {
    Track t;
    t.id.hash         = sha256File(path);
    t.path            = path;
    t.fileSize        = static_cast<int64_t>(fs::file_size(path));
    t.addedAt         = "2026-01-01T00:00:00Z";
    t.needsReanalysis = true;
    return t;
}

struct Fixture {
    TempDir dir;
    Database db{":memory:"};
    SqliteTrackRepository repo{db};
    std::atomic<bool> noCancel{false};

    Track addPending(const std::string& name, float freq) {
        auto t = pendingTrack(writeWav(dir.path / name, freq));
        repo.save(t);
        return t;
    }
};

} // namespace

TEST_CASE("analyses_pending_tracks_and_clears_flag") {
    Fixture f;
    const auto t = f.addPending("a.wav", 440.f);

    const auto rep = ReanalysisService{}.run(f.repo, nullptr, f.noCancel);
    CHECK(rep.done == 1);
    CHECK(rep.missingFile == 0);
    CHECK(rep.failed == 0);

    const auto got = f.repo.find(t.id);
    REQUIRE(got.has_value());
    CHECK_FALSE(got->needsReanalysis);
    CHECK(got->codec == Codec::Lossless);
    CHECK(got->durationSec == doctest::Approx(1.0).epsilon(0.001));
    CHECK(got->analysis.integratedLufs.has_value());
    CHECK(got->analysis.truePeakDbtp.has_value());
    CHECK(got->analysis.overallRmsDb > -60.f);
    CHECK(got->path == t.path);
    CHECK(f.repo.listNeedingReanalysis().empty());
}

TEST_CASE("missing_file_stays_pending_and_is_counted") {
    Fixture f;
    const auto t = f.addPending("gone.wav", 300.f);
    fs::remove(t.path);

    const auto rep = ReanalysisService{}.run(f.repo, nullptr, f.noCancel);
    CHECK(rep.done == 0);
    CHECK(rep.missingFile == 1);
    CHECK(f.repo.find(t.id)->needsReanalysis);
    CHECK(f.repo.listNeedingReanalysis().size() == 1);
}

TEST_CASE("changed_file_is_reported_not_analysed") {
    Fixture f;
    const auto t = f.addPending("c.wav", 500.f);
    writeWav(t.path, 900.f);  // content replaced after the hash was recorded

    const auto rep = ReanalysisService{}.run(f.repo, nullptr, f.noCancel);
    CHECK(rep.done == 0);
    CHECK(rep.hashMismatch == 1);
    const auto got = f.repo.find(t.id);
    CHECK(got->needsReanalysis);
    CHECK_FALSE(got->analysis.integratedLufs.has_value());
}

TEST_CASE("already_analysed_tracks_are_not_touched") {
    Fixture f;
    auto t = pendingTrack(writeWav(f.dir.path / "done.wav", 440.f));
    t.needsReanalysis = false;
    t.durationSec     = 42.0;
    f.repo.save(t);

    const auto rep = ReanalysisService{}.run(f.repo, nullptr, f.noCancel);
    CHECK(rep.done == 0);
    CHECK(f.repo.find(t.id)->durationSec == doctest::Approx(42.0));
}

TEST_CASE("progress_reaches_total") {
    Fixture f;
    for (int i = 0; i < 5; ++i) f.addPending("p" + std::to_string(i) + ".wav", 200.f + 50.f * static_cast<float>(i));
    fs::remove(f.dir.path / "p0.wav");

    int lastDone = -1, lastTotal = -1, calls = 0;
    const auto rep = ReanalysisService{}.run(f.repo,
        [&](int d, int tot) { lastDone = d; lastTotal = tot; ++calls; }, f.noCancel);
    CHECK(rep.done == 4);
    CHECK(rep.missingFile == 1);
    CHECK(lastTotal == 5);
    CHECK(lastDone == 5);
    CHECK(calls == 5);
}

TEST_CASE("cancel_stops_early_and_second_run_finishes") {
    Fixture f;
    constexpr int N = 12;
    for (int i = 0; i < N; ++i) f.addPending("k" + std::to_string(i) + ".wav", 200.f + 37.f * static_cast<float>(i));

    std::atomic<bool> cancel{false};
    // Cancel from the (serialised) progress callback: no write may start after it.
    const auto first = ReanalysisService{}.run(f.repo,
        [&](int d, int) { if (d >= 2) cancel = true; }, cancel);
    CHECK(first.cancelled);
    CHECK(first.done == 2);
    CHECK(static_cast<int>(f.repo.listNeedingReanalysis().size()) == N - first.done);

    cancel = false;
    const auto second = ReanalysisService{}.run(f.repo, nullptr, cancel);
    CHECK_FALSE(second.cancelled);
    CHECK(second.done == N - first.done);  // finished ones were not redone
    CHECK(f.repo.listNeedingReanalysis().empty());
}

TEST_CASE("cancel_before_start_touches_nothing") {
    Fixture f;
    for (int i = 0; i < 4; ++i) f.addPending("s" + std::to_string(i) + ".wav", 200.f + 50.f * static_cast<float>(i));
    std::atomic<bool> cancel{true};
    const auto rep = ReanalysisService{}.run(f.repo, nullptr, cancel);
    CHECK(rep.cancelled);
    CHECK(rep.done == 0);
    CHECK(f.repo.listNeedingReanalysis().size() == 4);
}

TEST_CASE("throwing_progress_callback_is_survivable_and_counts_consistent") {
    Fixture f;
    for (int i = 0; i < 4; ++i) f.addPending("t" + std::to_string(i) + ".wav", 200.f + 50.f * static_cast<float>(i));
    fs::remove(f.dir.path / "t0.wav");  // exercise the missing-file branch too

    const auto rep = ReanalysisService{}.run(f.repo,
        [](int, int) { throw std::runtime_error("boom"); }, f.noCancel);
    CHECK(rep.done == 3);
    CHECK(rep.missingFile == 1);
    CHECK(rep.failed == 0);
    CHECK(f.repo.listNeedingReanalysis().size() == 1);
}

TEST_CASE("report_lists_paths_and_reasons") {
    Fixture f;
    f.addPending("ok.wav", 440.f);
    const auto gone    = f.addPending("gone.wav", 300.f);
    const auto changed = f.addPending("chg.wav", 500.f);
    const auto broken  = f.addPending("bad.wav", 700.f);
    fs::remove(gone.path);
    writeWav(changed.path, 900.f);
    {   // same hash recorded, but content no longer decodable: rewrite hash to match
        std::ofstream(broken.path, std::ios::binary | std::ios::trunc) << "not audio";
        auto t = broken; t.id.hash = sha256File(broken.path);
        f.repo.remove(broken.id);
        f.repo.save(t);
    }
    const auto rep = ReanalysisService{}.run(f.repo, nullptr, f.noCancel);
    CHECK(rep.done == 1);
    REQUIRE(rep.missingPaths.size() == 1);
    CHECK(rep.missingPaths[0] == gone.path);
    REQUIRE(rep.mismatchPaths.size() == 1);
    CHECK(rep.mismatchPaths[0] == changed.path);
    REQUIRE(rep.failedMessages.size() == 1);
    CHECK(rep.failedMessages[0].rfind(broken.path + ": ", 0) == 0);
    CHECK_FALSE(rep.cancelled);
}

TEST_CASE("update_analysis_keeps_preset_memberships") {
    Fixture f;
    const auto t = f.addPending("m.wav", 440.f);
    SqlitePresetRepository presets(f.db);
    Preset p;
    p.id.uuid = "preset-1"; p.name = "P"; p.createdAt = "2026-01-01T00:00:00Z";
    p.trackIds = {t.id};
    presets.save(p);

    ReanalysisService{}.run(f.repo, nullptr, f.noCancel);

    REQUIRE(presets.find(p.id).has_value());
    CHECK(presets.find(p.id)->trackIds.size() == 1);
    const auto tracks = presets.tracksFor(p.id);
    REQUIRE(tracks.size() == 1);
    CHECK(tracks[0].analysis.integratedLufs.has_value());
    CHECK_FALSE(tracks[0].needsReanalysis);
}

TEST_CASE("preset_tracks_for_returns_v2_fields") {
    Fixture f;
    auto a = pendingTrack(writeWav(f.dir.path / "x.wav", 440.f));
    auto b = pendingTrack(writeWav(f.dir.path / "y.wav", 660.f));
    a.needsReanalysis = b.needsReanalysis = false;
    a.codec = Codec::Lossless; a.durationSec = 12.5;
    a.analysis.integratedLufs = -14.5f; a.analysis.lra = 6.f;
    a.analysis.bandWidthDb[2] = 3.25f;
    b.codec = Codec::Lossy;
    f.repo.save(a); f.repo.save(b);

    SqlitePresetRepository presets(f.db);
    Preset p; p.id.uuid = "p2"; p.name = "Two"; p.createdAt = "2026-01-01T00:00:00Z";
    p.trackIds = {a.id, b.id};
    presets.save(p);

    const auto tracks = presets.tracksFor(p.id);
    REQUIRE(tracks.size() == 2);
    const auto& ta = tracks[0].id == a.id ? tracks[0] : tracks[1];
    CHECK(ta.codec == Codec::Lossless);
    CHECK(ta.durationSec == doctest::Approx(12.5));
    CHECK(ta.analysis.integratedLufs.value() == doctest::Approx(-14.5f));
    CHECK(ta.analysis.lra == doctest::Approx(6.f));
    CHECK(ta.analysis.bandWidthDb[2].value() == doctest::Approx(3.25f));
    CHECK(ta.fileSize == a.fileSize);
}
