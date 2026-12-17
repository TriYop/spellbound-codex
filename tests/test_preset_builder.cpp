#include "preset_builder/services/stats_service.hpp"

#include <doctest.h>
#include <cctype>

#include <array>

using pb::StatsService;
using pb::Track;
using pb::PresetStats;

static Track makeTrack(std::array<float, 7> bandRms,
                       std::array<float, 7> bandCorr,
                       std::array<float, 7> bandTransient,
                       float overallRms, float overallCorr)
{
    Track t;
    t.analysis.bandRmsDb       = bandRms;
    t.analysis.bandCorr        = bandCorr;
    t.analysis.bandTransientDb = bandTransient;
    t.analysis.overallRmsDb    = overallRms;
    t.analysis.overallCorr     = overallCorr;
    return t;
}

TEST_CASE("StatsService::compute returns zero stats for empty input") {
    StatsService svc;
    auto stats = svc.compute({});
    CHECK(stats.bandRmsDb[0]   == doctest::Approx(0.f));
    CHECK(stats.overallRmsDb   == doctest::Approx(0.f));
    CHECK(stats.overallCorrMin == doctest::Approx(0.f));
}

TEST_CASE("StatsService::compute single track: stats equal track values") {
    StatsService svc;
    Track t = makeTrack(
        {-20, -18, -16, -14, -12, -10, -8},
        {0.9f, 0.8f, 0.7f, 0.6f, 0.5f, 0.4f, 0.3f},
        {6, 5, 4, 3, 2, 1, 0},
        -18.f, 0.85f);

    auto stats = svc.compute({t});

    for (int i = 0; i < 7; ++i) {
        CHECK(stats.bandRmsDb[static_cast<size_t>(i)]
              == doctest::Approx(t.analysis.bandRmsDb[static_cast<size_t>(i)]));
        CHECK(stats.bandCorrMin[static_cast<size_t>(i)]
              == doctest::Approx(t.analysis.bandCorr[static_cast<size_t>(i)]));
        CHECK(stats.bandTransientDb[static_cast<size_t>(i)]
              == doctest::Approx(t.analysis.bandTransientDb[static_cast<size_t>(i)]));
    }
    CHECK(stats.overallRmsDb   == doctest::Approx(-18.f));
    CHECK(stats.overallCorrMin == doctest::Approx(0.85f));
}

TEST_CASE("StatsService::compute three tracks: mean, p10, median") {
    StatsService svc;

    // bandRmsDb band0: mean of -20, -18, -16 = -18
    // bandCorr  band0: p10 of 0.3, 0.5, 0.8 → sorted[floor(0.1*3)=0] = 0.3
    // bandTrans band0: median of 5, 3, 7 → sorted[3,5,7] middle = 5
    // overallRmsDb: mean of -10, -20, -15 = -15
    // overallCorr p10: sorted [0.4, 0.7, 0.9], idx=0 → 0.4
    Track t0 = makeTrack({-20,0,0,0,0,0,0}, {0.3f,0,0,0,0,0,0}, {5,0,0,0,0,0,0}, -10.f, 0.9f);
    Track t1 = makeTrack({-18,0,0,0,0,0,0}, {0.5f,0,0,0,0,0,0}, {3,0,0,0,0,0,0}, -20.f, 0.4f);
    Track t2 = makeTrack({-16,0,0,0,0,0,0}, {0.8f,0,0,0,0,0,0}, {7,0,0,0,0,0,0}, -15.f, 0.7f);

    auto stats = svc.compute({t0, t1, t2});

    CHECK(stats.bandRmsDb[0]       == doctest::Approx(-18.f));
    CHECK(stats.bandCorrMin[0]     == doctest::Approx(0.3f));
    CHECK(stats.bandTransientDb[0] == doctest::Approx(5.f));
    CHECK(stats.overallRmsDb       == doctest::Approx(-15.f));
    CHECK(stats.overallCorrMin     == doctest::Approx(0.4f));
}

TEST_CASE("StatsService::compute four tracks: even-n median averages two middles") {
    StatsService svc;
    std::array<float, 7> z{};
    // bandTransientDb band0: sorted [3,5,7,9] → median = (5+7)/2 = 6
    Track t0 = makeTrack(z, z, {3,0,0,0,0,0,0}, 0.f, 0.f);
    Track t1 = makeTrack(z, z, {9,0,0,0,0,0,0}, 0.f, 0.f);
    Track t2 = makeTrack(z, z, {5,0,0,0,0,0,0}, 0.f, 0.f);
    Track t3 = makeTrack(z, z, {7,0,0,0,0,0,0}, 0.f, 0.f);

    auto stats = svc.compute({t0, t1, t2, t3});

    CHECK(stats.bandTransientDb[0] == doctest::Approx(6.f));
}

#include "preset_builder/services/export_service.hpp"
#include "mastertweak/preset.hpp"

#include <chrono>
#include <random>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace fs_pb = std::filesystem;

static std::string readFileStr(const std::string& path) {
    std::ifstream in(path);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

TEST_CASE("ExportService::exportXml writes MixAdvice-compatible XML") {
    pb::Preset preset;
    preset.name        = "Test Preset";
    preset.description = "Unit test preset";

    pb::PresetStats stats;
    stats.bandRmsDb       = {-20.f, -18.f, -16.f, -14.f, -12.f, -10.f, -8.f};
    stats.bandCorrMin     = {0.9f, 0.8f, 0.7f, 0.6f, 0.5f, 0.4f, 0.3f};
    stats.bandTransientDb = {6.f, 5.f, 4.f, 3.f, 2.f, 1.f, 0.f};
    stats.overallRmsDb    = -18.f;
    stats.overallCorrMin  =  0.7f;

    const auto tmp = (fs_pb::temp_directory_path() / "pb_test_export.xml").string();

    pb::ExportService svc;
    svc.exportXml(preset, stats, tmp);

    const std::string xml = readFileStr(tmp);
    fs_pb::remove(tmp);

    CHECK(xml.find("name=\"Test Preset\"")             != std::string::npos);
    CHECK(xml.find("description=\"Unit test preset\"") != std::string::npos);
    CHECK(xml.find("<MixAdvicePreset")                 != std::string::npos);
    CHECK(xml.find("<BandRmsDb")                       != std::string::npos);
    CHECK(xml.find("<BandMinCorr")                     != std::string::npos);
    CHECK(xml.find("<BandTransientDb")                 != std::string::npos);
    CHECK(xml.find("<Overall")                         != std::string::npos);
    CHECK(xml.find("rmsDb=")                           != std::string::npos);
    CHECK(xml.find("minCorr=")                         != std::string::npos);
    CHECK(xml.find("sub=\"-20.")                       != std::string::npos);
}

TEST_CASE("ExportService::exportXml: XML special chars in name are escaped") {
    pb::Preset preset;
    preset.name        = "Rock & Roll";
    preset.description = "Test \"quotes\"";

    pb::PresetStats stats;  // zero-filled

    const auto tmp = (fs_pb::temp_directory_path() / "pb_test_escape.xml").string();
    pb::ExportService svc;
    svc.exportXml(preset, stats, tmp);

    const std::string xml = readFileStr(tmp);
    fs_pb::remove(tmp);

    CHECK(xml.find("&amp;")  != std::string::npos);
    CHECK(xml.find("&quot;") != std::string::npos);
}

TEST_CASE("ExportService::exportXml round-trips through mt::loadPreset") {
    pb::Preset preset;
    preset.name        = "RoundTripTest";
    preset.description = "verifies schema compatibility";

    pb::PresetStats stats;
    stats.bandRmsDb       = {-20.f, -18.f, -16.f, -14.f, -12.f, -10.f, -8.f};
    stats.bandCorrMin     = {0.9f, 0.8f, 0.7f, 0.6f, 0.5f, 0.4f, 0.3f};
    stats.bandTransientDb = {6.f, 5.f, 4.f, 3.f, 2.f, 1.f, 0.f};
    stats.overallRmsDb    = -18.f;
    stats.overallCorrMin  =  0.7f;

    const auto tmp = (fs_pb::temp_directory_path() / "pb_roundtrip.xml").string();
    pb::ExportService svc;
    svc.exportXml(preset, stats, tmp);

    std::string err;
    const auto loaded = mt::loadPreset(tmp, &err);
    fs_pb::remove(tmp);

    REQUIRE_MESSAGE(loaded.has_value(), err);
    CHECK(loaded->name        == "RoundTripTest");
    CHECK(loaded->overallRmsDb == doctest::Approx(-18.f));
    CHECK(loaded->bandRmsDb[0] == doctest::Approx(-20.f));
    CHECK(loaded->bandMinCorr[0] == doctest::Approx(0.9f));
}

#include "preset_builder/services/ingest_service.hpp"

TEST_CASE("IngestService::parseFilenameMetadata: 'Artist - Title.wav'") {
    auto m = pb::IngestService::parseFilenameMetadata("The Artist - My Song.wav");
    REQUIRE(m.artist.has_value());
    REQUIRE(m.title.has_value());
    CHECK(*m.artist == "The Artist");
    CHECK(*m.title  == "My Song");
    CHECK(m.source  == pb::MetadataSource::filename);
}

TEST_CASE("IngestService::parseFilenameMetadata: em-dash separator") {
    // UTF-8 em-dash: 0xE2 0x80 0x93
    auto m = pb::IngestService::parseFilenameMetadata("DJ Name \xe2\x80\x93 Track Name.flac");
    REQUIRE(m.artist.has_value());
    REQUIRE(m.title.has_value());
    CHECK(*m.artist == "DJ Name");
    CHECK(*m.title  == "Track Name");
}

TEST_CASE("IngestService::parseFilenameMetadata: no separator gives title only") {
    auto m = pb::IngestService::parseFilenameMetadata("MySong.aiff");
    CHECK(!m.artist.has_value());
    REQUIRE(m.title.has_value());
    CHECK(*m.title == "MySong");
    CHECK(m.source == pb::MetadataSource::filename);
}

TEST_CASE("IngestService::parseFilenameMetadata: full path is handled") {
    auto m = pb::IngestService::parseFilenameMetadata("/home/user/music/Artist - Song.wav");
    REQUIRE(m.artist.has_value());
    CHECK(*m.artist == "Artist");
    REQUIRE(m.title.has_value());
    CHECK(*m.title == "Song");
}

#include "mastertweak/io.hpp"

#include <cmath>
#include <filesystem>
#include <map>

namespace fs_ingest = std::filesystem;

// ── Stubs ─────────────────────────────────────────────────────────────────────

struct StubTrackRepo : pb::TrackRepository {
    std::map<std::string, pb::Track> store;

    std::optional<pb::Track> find(const pb::TrackId& id) const override {
        auto it = store.find(id.hash);
        return it != store.end() ? std::optional{it->second} : std::nullopt;
    }
    std::optional<pb::Track> findByPath(const std::string&) const override {
        return std::nullopt;
    }
    std::vector<pb::Track> search(const pb::TrackFilter&) const override {
        std::vector<pb::Track> v;
        for (const auto& [k, t] : store) v.push_back(t);
        return v;
    }
    std::vector<pb::Track> findByMetadata(const std::string&, const std::string&) const override {
        return {};
    }
    bool existsByBasenameAndSize(const std::string& basename, int64_t size) const override {
        namespace fs = std::filesystem;
        for (const auto& [k, t] : store)
            if (fs::path(t.path).filename().string() == basename && t.fileSize == size)
                return true;
        return false;
    }
    void save(const pb::Track& t) override { store[t.id.hash] = t; }
    std::vector<pb::Track> listNeedingReanalysis() const override { return {}; }
    void updateAnalysis(const pb::TrackId&, const pb::TrackAnalysis&, double,
                        pb::Codec) override {}
    void remove(const pb::TrackId& id) override { store.erase(id.hash); }
};

struct AlwaysFailMetadataProvider : pb::MetadataProvider {
    std::optional<pb::TrackMetadata> lookup(const std::string&) override {
        return std::nullopt;
    }
};

struct AlwaysSucceedMetadataProvider : pb::MetadataProvider {
    std::optional<pb::TrackMetadata> lookup(const std::string&) override {
        pb::TrackMetadata m;
        m.title  = "AcoustID Title";
        m.artist = "AcoustID Artist";
        m.source = pb::MetadataSource::acoustid;
        return m;
    }
};

static std::string writeSineWav(const std::string& path,
                                float freqHz = 440.f,
                                int sr = 44100,
                                float durationSec = 0.5f)
{
    mt::AudioFile f;
    f.sampleRate  = sr;
    f.numChannels = 2;
    f.numFrames   = static_cast<int>(durationSec * static_cast<float>(sr));
    f.bitDepth    = 24;
    f.samples.resize(2, std::vector<float>(static_cast<size_t>(f.numFrames)));
    for (int i = 0; i < f.numFrames; ++i) {
        const float s = 0.5f * std::sin(
            2.f * 3.14159265f * freqHz * static_cast<float>(i) / static_cast<float>(sr));
        f.samples[0][static_cast<size_t>(i)] = s;
        f.samples[1][static_cast<size_t>(i)] = s;
    }
    const std::string ext = fs_ingest::path(path).extension().string();
    const bool isFlac = (ext == ".flac");
    mt::writeAudioFile(path, f, {24, isFlac});
    return path;
}

// ── Tests ─────────────────────────────────────────────────────────────────────

TEST_CASE("IngestService::ingest single file: added=1, track stored") {
    const auto wav = writeSineWav(
        (fs_ingest::temp_directory_path() / "pb_ingest_test.wav").string());

    StubTrackRepo repo;
    AlwaysSucceedMetadataProvider meta;
    pb::IngestService svc;

    auto report = svc.ingest(wav, repo, meta);

    CHECK(report.added   == 1);
    CHECK(report.skipped == 0);
    CHECK(report.failed  == 0);
    CHECK(repo.store.size() == 1);

    const auto& stored = repo.store.begin()->second;
    CHECK(stored.metadata.source == pb::MetadataSource::acoustid);
    REQUIRE(stored.metadata.title.has_value());
    CHECK(*stored.metadata.title == "AcoustID Title");

    fs_ingest::remove(wav);
}

TEST_CASE("IngestService::ingest_sets_codec_and_duration") {
    const auto wav = writeSineWav(
        (fs_ingest::temp_directory_path() / "pb_ingest_codec.wav").string(),
        440.f, 44100, 1.0f);

    StubTrackRepo repo;
    AlwaysFailMetadataProvider meta;
    pb::IngestService svc;
    REQUIRE(svc.ingest(wav, repo, meta).added == 1);

    const auto& t = repo.store.begin()->second;
    CHECK(t.codec == pb::Codec::Lossless);
    CHECK(t.durationSec == doctest::Approx(1.0).epsilon(0.01));
    CHECK(!t.needsReanalysis);
    fs_ingest::remove(wav);
}

TEST_CASE("IngestService::ingest fills the enriched analysis fields") {
    const auto wav = writeSineWav(
        (fs_ingest::temp_directory_path() / "pb_ingest_enriched.wav").string(),
        440.f, 44100, 1.0f);

    StubTrackRepo repo;
    AlwaysFailMetadataProvider meta;
    pb::IngestService svc;
    REQUIRE(svc.ingest(wav, repo, meta).added == 1);

    const auto& a = repo.store.begin()->second.analysis;
    CHECK(a.integratedLufs.has_value());
    CHECK(a.plrDb.has_value());
    CHECK(a.truePeakDbtp.has_value());
    bool anyWidth = false;
    for (const auto& w : a.bandWidthDb) anyWidth = anyWidth || w.has_value();
    CHECK(anyWidth);
    fs_ingest::remove(wav);
}

TEST_CASE("IngestService::ingest same file twice: second call skipped") {
    const auto wav = writeSineWav(
        (fs_ingest::temp_directory_path() / "pb_ingest_dup.wav").string());

    StubTrackRepo repo;
    AlwaysSucceedMetadataProvider meta;
    pb::IngestService svc;

    svc.ingest(wav, repo, meta);
    auto report2 = svc.ingest(wav, repo, meta);

    CHECK(report2.added   == 0);
    CHECK(report2.skipped == 1);
    CHECK(repo.store.size() == 1);

    fs_ingest::remove(wav);
}

TEST_CASE("IngestService::ingest: metadata fallback on provider failure") {
    const auto wavPath = (fs_ingest::temp_directory_path() /
                          "Test Artist - My Track.wav").string();
    writeSineWav(wavPath);

    StubTrackRepo repo;
    AlwaysFailMetadataProvider meta;
    pb::IngestService svc;

    auto report = svc.ingest(wavPath, repo, meta);

    CHECK(report.added == 1);
    REQUIRE(repo.store.size() == 1);
    const auto& stored = repo.store.begin()->second;
    CHECK(stored.metadata.source == pb::MetadataSource::filename);
    REQUIRE(stored.metadata.artist.has_value());
    CHECK(*stored.metadata.artist == "Test Artist");
    REQUIRE(stored.metadata.title.has_value());
    CHECK(*stored.metadata.title  == "My Track");

    fs_ingest::remove(wavPath);
}

TEST_CASE("IngestService::ingest: parallel batch — all files ingested correctly") {
    const auto dir = fs_ingest::temp_directory_path() / "pb_ingest_parallel";
    fs_ingest::create_directories(dir);
    constexpr int N = 8;
    for (int k = 0; k < N; ++k)
        writeSineWav((dir / ("track_" + std::to_string(k) + ".wav")).string(),
                     200.f + static_cast<float>(k) * 100.f);

    StubTrackRepo repo;
    AlwaysSucceedMetadataProvider meta;
    pb::IngestService svc;

    auto report = svc.ingest(dir.string(), repo, meta);

    CHECK(report.added   == N);
    CHECK(report.skipped == 0);
    CHECK(report.failed  == 0);
    CHECK(static_cast<int>(repo.store.size()) == N);

    fs_ingest::remove_all(dir);
}

TEST_CASE("IngestService::ingest directory: scans recursively") {
    const auto dir = fs_ingest::temp_directory_path() / "pb_ingest_dir";
    fs_ingest::create_directories(dir / "sub");

    writeSineWav((dir / "track1.wav").string());
    writeSineWav((dir / "sub" / "track2.flac").string());
    // Write a non-audio file that should be ignored
    { std::ofstream f((dir / "README.txt").string()); f << "ignore me"; }

    StubTrackRepo repo;
    AlwaysSucceedMetadataProvider meta;
    pb::IngestService svc;

    auto report = svc.ingest(dir.string(), repo, meta);

    CHECK(report.added  == 2);
    CHECK(report.failed == 0);
    CHECK(repo.store.size() == 2);

    fs_ingest::remove_all(dir);
}

TEST_CASE("IngestService::ingest: basename+size already in DB → skipped without hashing") {
    // First ingest adds the file to the repo.
    // Second scan brings a DIFFERENT file with the same basename and byte size.
    // The DB pre-check (basename+size) must skip it before computing the hash.
    const auto dir1 = fs_ingest::temp_directory_path() / "pb_ingest_db_dedup1";
    const auto dir2 = fs_ingest::temp_directory_path() / "pb_ingest_db_dedup2";
    fs_ingest::create_directories(dir1);
    fs_ingest::create_directories(dir2);

    const std::string name = "Track.wav";
    writeSineWav((dir1 / name).string(), 440.f);  // ingested first
    writeSineWav((dir2 / name).string(), 880.f);  // same basename+size, different content

    StubTrackRepo repo;
    AlwaysSucceedMetadataProvider meta;
    pb::IngestService svc;

    auto r1 = svc.ingest((dir1 / name).string(), repo, meta);
    CHECK(r1.added == 1);

    // Second file has a different hash → without DB pre-check it would be added
    auto r2 = svc.ingest((dir2 / name).string(), repo, meta);
    CHECK(r2.added   == 0);
    CHECK(r2.skipped == 1);
    CHECK(repo.store.size() == 1);

    fs_ingest::remove_all(dir1);
    fs_ingest::remove_all(dir2);
}

TEST_CASE("IngestService::ingest directory: same basename+size in two subdirs → second dismissed without hashing") {
    // Two WAV files with identical basename and byte size but different audio content
    // (different frequency → different SHA-256). Without basename+size dedup the current
    // hash-based check would add both. With dedup the second must be skipped.
    const auto dir = fs_ingest::temp_directory_path() / "pb_ingest_dedup";
    fs_ingest::create_directories(dir / "sub1");
    fs_ingest::create_directories(dir / "sub2");

    const std::string name = "My Song.wav";
    writeSineWav((dir / "sub1" / name).string(), 440.f);   // 440 Hz sine
    writeSineWav((dir / "sub2" / name).string(), 880.f);   // 880 Hz sine — same size, different content

    StubTrackRepo repo;
    AlwaysSucceedMetadataProvider meta;
    pb::IngestService svc;

    auto report = svc.ingest(dir.string(), repo, meta);

    CHECK(report.added   == 1);
    CHECK(report.skipped == 1);
    CHECK(report.failed  == 0);
    CHECK(repo.store.size() == 1);

    fs_ingest::remove_all(dir);
}

#include "preset_builder/adapters/database.hpp"
#include "preset_builder/adapters/sqlite_track_repository.hpp"

static pb::Track makeSampleTrack(const std::string& hash = "abc123",
                                 const std::string& path = "/tmp/song.wav") {
    pb::Track t;
    t.id      = pb::TrackId{hash};
    t.path    = path;
    t.addedAt = "2026-05-29T12:00:00Z";
    t.metadata.artist = "Test Artist";
    t.metadata.title  = "Test Song";
    t.metadata.genre  = "Rock";
    t.metadata.source = pb::MetadataSource::filename;
    t.analysis.bandRmsDb[0]       = -20.f;
    t.analysis.bandCorr[0]        =  0.9f;
    t.analysis.bandTransientDb[0] =  6.f;
    t.analysis.overallRmsDb       = -18.f;
    t.analysis.overallCorr        =  0.85f;
    return t;
}

TEST_CASE("SqliteTrackRepository: save and find by id") {
    pb::Database db(":memory:");
    pb::SqliteTrackRepository repo(db);

    const auto track = makeSampleTrack("hash001");
    repo.save(track);

    const auto found = repo.find(pb::TrackId{"hash001"});
    REQUIRE(found.has_value());
    CHECK(found->id.hash               == "hash001");
    CHECK(found->path                  == "/tmp/song.wav");
    CHECK(found->metadata.artist       == track.metadata.artist);
    CHECK(found->metadata.title        == track.metadata.title);
    CHECK(found->metadata.genre        == track.metadata.genre);
    CHECK(found->analysis.bandRmsDb[0]  == doctest::Approx(-20.f));
    CHECK(found->analysis.bandCorr[0]   == doctest::Approx(0.9f));
    CHECK(found->analysis.overallCorr   == doctest::Approx(0.85f));
}

TEST_CASE("SqliteTrackRepository: find returns nullopt for unknown id") {
    pb::Database db(":memory:");
    pb::SqliteTrackRepository repo(db);
    CHECK(!repo.find(pb::TrackId{"nope"}).has_value());
}

TEST_CASE("SqliteTrackRepository: findByPath") {
    pb::Database db(":memory:");
    pb::SqliteTrackRepository repo(db);

    repo.save(makeSampleTrack("h1", "/music/a.wav"));
    const auto found = repo.findByPath("/music/a.wav");
    REQUIRE(found.has_value());
    CHECK(found->id.hash == "h1");
}

TEST_CASE("SqliteTrackRepository: search by artist") {
    pb::Database db(":memory:");
    pb::SqliteTrackRepository repo(db);

    auto t1 = makeSampleTrack("h1", "/a.wav"); t1.metadata.artist = "Beatles";
    auto t2 = makeSampleTrack("h2", "/b.wav"); t2.metadata.artist = "Rolling Stones";
    repo.save(t1);
    repo.save(t2);

    pb::TrackFilter filter;
    filter.artist = "beatles";  // case-insensitive
    const auto results = repo.search(filter);
    REQUIRE(results.size() == 1);
    CHECK(results[0].id.hash == "h1");
}

TEST_CASE("SqliteTrackRepository: search by artist AND genre") {
    pb::Database db(":memory:");
    pb::SqliteTrackRepository repo(db);

    auto t1 = makeSampleTrack("h1"); t1.metadata.artist = "Metallica"; t1.metadata.genre = "Metal";
    auto t2 = makeSampleTrack("h2", "/b.wav"); t2.metadata.artist = "Metallica"; t2.metadata.genre = "Rock";
    repo.save(t1);
    repo.save(t2);

    pb::TrackFilter filter;
    filter.artist = "metallica";
    filter.genre  = "metal";
    const auto results = repo.search(filter);
    REQUIRE(results.size() == 1);
    CHECK(results[0].id.hash == "h1");
}

TEST_CASE("SqliteTrackRepository: empty filter returns all tracks") {
    pb::Database db(":memory:");
    pb::SqliteTrackRepository repo(db);
    repo.save(makeSampleTrack("h1", "/a.wav"));
    repo.save(makeSampleTrack("h2", "/b.wav"));
    CHECK(repo.search({}).size() == 2);
}

TEST_CASE("SqliteTrackRepository: remove") {
    pb::Database db(":memory:");
    pb::SqliteTrackRepository repo(db);
    repo.save(makeSampleTrack("h1"));
    repo.remove(pb::TrackId{"h1"});
    CHECK(!repo.find(pb::TrackId{"h1"}).has_value());
}

#include "preset_builder/adapters/sqlite_preset_repository.hpp"

static pb::Preset makePreset(const std::string& uuid = "uuid-1",
                              const std::string& name = "My Preset") {
    pb::Preset p;
    p.id          = pb::PresetId{uuid};
    p.name        = name;
    p.description = "Test description";
    p.createdAt   = "2026-05-29T12:00:00Z";
    return p;
}

TEST_CASE("SqlitePresetRepository: save and find by id") {
    pb::Database db(":memory:");
    pb::SqlitePresetRepository repo(db);

    auto preset = makePreset("uuid-42", "Rock Preset");
    repo.save(preset);

    const auto found = repo.find(pb::PresetId{"uuid-42"});
    REQUIRE(found.has_value());
    CHECK(found->name        == "Rock Preset");
    CHECK(found->description == "Test description");
}

TEST_CASE("SqlitePresetRepository: find returns nullopt for unknown id") {
    pb::Database db(":memory:");
    pb::SqlitePresetRepository repo(db);
    CHECK(!repo.find(pb::PresetId{"missing"}).has_value());
}

TEST_CASE("SqlitePresetRepository: listAll") {
    pb::Database db(":memory:");
    pb::SqlitePresetRepository repo(db);
    repo.save(makePreset("u1", "P1"));
    repo.save(makePreset("u2", "P2"));
    CHECK(repo.listAll().size() == 2);
}

TEST_CASE("SqlitePresetRepository: save stores trackIds and tracksFor returns them") {
    pb::Database db(":memory:");
    pb::SqliteTrackRepository  trackRepo(db);
    pb::SqlitePresetRepository presetRepo(db);

    auto t1 = makeSampleTrack("th1", "/a.wav");
    auto t2 = makeSampleTrack("th2", "/b.wav");
    trackRepo.save(t1);
    trackRepo.save(t2);

    pb::Preset preset = makePreset("p1");
    preset.trackIds   = {pb::TrackId{"th1"}, pb::TrackId{"th2"}};
    presetRepo.save(preset);

    const auto tracks = presetRepo.tracksFor(pb::PresetId{"p1"});
    REQUIRE(tracks.size() == 2);

    const auto loaded = presetRepo.find(pb::PresetId{"p1"});
    REQUIRE(loaded.has_value());
    CHECK(loaded->trackIds.size() == 2);
}

TEST_CASE("SqlitePresetRepository: remove deletes preset and preset_tracks") {
    pb::Database db(":memory:");
    pb::SqliteTrackRepository  trackRepo(db);
    pb::SqlitePresetRepository presetRepo(db);

    trackRepo.save(makeSampleTrack("th1"));
    pb::Preset p = makePreset("p1");
    p.trackIds   = {pb::TrackId{"th1"}};
    presetRepo.save(p);

    presetRepo.remove(pb::PresetId{"p1"});

    CHECK(!presetRepo.find(pb::PresetId{"p1"}).has_value());
    CHECK(presetRepo.listAll().empty());
}

// ── ExportService::exportPreset (enriched v2, XDG dir) ──────────────────────
#include "audioplugins/common/analysis/SpellboundPaths.h"
#include "audioplugins/common/analysis/PresetIO.h"

namespace {
namespace an = audioplugins::common::analysis;

fs_pb::path freshTmpDir(const std::string& tag) {
    static int counter = 0;
    static const auto salt = std::to_string(std::random_device{}()) + "_" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto d = fs_pb::temp_directory_path() /
        ("mt_export_" + tag + "_" + salt + "_" + std::to_string(++counter));
    fs_pb::remove_all(d);
    return d;  // deliberately not created: exportPreset must create it
}

pb::Track exportTrack(float rms) {
    pb::Track t;
    t.analysis.bandRmsDb.fill(rms);
    t.analysis.bandCorr.fill(0.8f);
    t.analysis.bandTransientDb.fill(5.f);
    t.analysis.overallRmsDb = rms;
    t.analysis.overallCorr  = 0.9f;
    return t;
}

pb::Preset namedPreset(const std::string& n) {
    pb::Preset p;
    p.name = n;
    p.description = "d";
    return p;
}
} // namespace

TEST_CASE("export_writes_v2_xml_in_dir") {
    const auto dir = freshTmpDir("v2");
    auto t = exportTrack(-18.f);
    t.analysis.integratedLufs = -14.f;
    pb::ExportService svc;
    const auto path = svc.exportPreset(namedPreset("Rock"), {t}, dir.string());
    CHECK(fs_pb::path(path) == dir / "Rock.xml");
    CHECK(fs_pb::exists(path));
    const auto xml = readFileStr(path);
    CHECK(xml.find("schemaVersion=\"2.0\"") != std::string::npos);
    const auto loaded = an::PresetIO::load(path);
    REQUIRE(loaded.has_value());
    REQUIRE(loaded->integratedLufs.has_value());
    CHECK(*loaded->integratedLufs == doctest::Approx(-14.f));
    fs_pb::remove_all(dir);
}

TEST_CASE("export_omits_optional_fields_when_no_track_has_them") {
    const auto dir = freshTmpDir("omit");
    pb::ExportService svc;
    const auto path = svc.exportPreset(namedPreset("Plain"), {exportTrack(-20.f), exportTrack(-18.f)}, dir.string());
    const auto loaded = an::PresetIO::load(path);
    REQUIRE(loaded.has_value());
    CHECK_FALSE(loaded->integratedLufs.has_value());
    CHECK_FALSE(loaded->plrDb.has_value());
    CHECK_FALSE(loaded->lraLu.has_value());
    CHECK_FALSE(loaded->truePeakDbtp.has_value());
    for (const auto& w : loaded->bandWidthDb) CHECK_FALSE(w.has_value());
    // Not only absent after parsing: absent in the raw XML too.
    const auto xml = readFileStr(path);
    for (const char* k : {"integratedLufs", "plrDb", "lra", "truePeak", "bandWidth", "BandWidth"})
        CHECK_MESSAGE(xml.find(k) == std::string::npos, k);
    fs_pb::remove_all(dir);
}

TEST_CASE("export_averages_only_tracks_with_value") {
    const auto dir = freshTmpDir("avg");
    auto a = exportTrack(-18.f); a.analysis.plrDb = 10.f; a.analysis.lra = 4.f;
    auto b = exportTrack(-18.f); b.analysis.plrDb = 14.f; b.analysis.bandWidthDb[2] = 0.5f;
    auto c = exportTrack(-18.f);  // no new fields
    pb::ExportService svc;
    const auto path = svc.exportPreset(namedPreset("Avg"), {a, b, c}, dir.string());
    const auto loaded = an::PresetIO::load(path);
    REQUIRE(loaded.has_value());
    REQUIRE(loaded->plrDb.has_value());
    CHECK(*loaded->plrDb == doctest::Approx(12.f));
    REQUIRE(loaded->lraLu.has_value());
    CHECK(*loaded->lraLu == doctest::Approx(4.f));
    REQUIRE(loaded->bandWidthDb[2].has_value());
    CHECK(*loaded->bandWidthDb[2] == doctest::Approx(0.5f));
    CHECK_FALSE(loaded->bandWidthDb[3].has_value());
    CHECK_FALSE(loaded->truePeakDbtp.has_value());
    fs_pb::remove_all(dir);
}

TEST_CASE("file_name_is_sanitised") {
    const auto dir = freshTmpDir("san");
    pb::ExportService svc;
    const auto path = fs_pb::path(svc.exportPreset(namedPreset("Rock/Pop: 90's"), {exportTrack(-18.f)}, dir.string()));
    CHECK(path.parent_path() == dir);
    CHECK(path.filename().string().rfind("Rock_Pop__90_s-", 0) == 0);
    for (const char* n : {"", ".", "..", "../.."}) {
        const auto p = fs_pb::path(svc.exportPreset(namedPreset(n), {exportTrack(-18.f)}, dir.string()));
        CHECK(p.parent_path() == dir);
        CHECK(p.stem().string() != "");
        CHECK(p.stem().string() != ".");
        CHECK(p.stem().string() != "..");
    }
    fs_pb::remove_all(dir);
}

TEST_CASE("export_overwrites_same_preset_file") {
    const auto dir = freshTmpDir("over");
    pb::ExportService svc;
    const auto p1 = svc.exportPreset(namedPreset("Same"), {exportTrack(-20.f)}, dir.string());
    const auto p2 = svc.exportPreset(namedPreset("Same"), {exportTrack(-10.f)}, dir.string());
    CHECK(p1 == p2);
    int n = 0;
    for (auto& e : fs_pb::directory_iterator(dir)) { (void)e; ++n; }
    CHECK(n == 1);
    const auto loaded = an::PresetIO::load(p2);
    REQUIRE(loaded.has_value());
    CHECK(loaded->overallRmsDb == doctest::Approx(-10.f));
    fs_pb::remove_all(dir);
}

TEST_CASE("exported_preset_loads_in_loadPresetLibrary") {
    const auto root = freshTmpDir("lib");
    an::SpellboundDirs dirs;
    dirs.userRoot = root / "user";
    dirs.systemRoot = root / "system";
    pb::ExportService svc;
    svc.exportPreset(namedPreset("Libby"), {exportTrack(-18.f)}, dirs.userPresets().string());
    const auto lib = an::loadPresetLibrary(dirs);
    REQUIRE(lib.size() == 1);
    CHECK(lib[0].name == "Libby");
    fs_pb::remove_all(root);
}

TEST_CASE("clean_name_has_no_suffix_and_same_name_reuses_file") {
    const auto dir = freshTmpDir("clean");
    CHECK(pb::ExportService::sanitiseFileName("Rock-Pop_1.2") == "Rock-Pop_1.2");
    pb::ExportService svc;
    const auto a = svc.exportPreset(namedPreset("Clean"), {exportTrack(-18.f)}, dir.string());
    const auto b = svc.exportPreset(namedPreset("Clean"), {exportTrack(-18.f)}, dir.string());
    CHECK(a == b);
    CHECK(fs_pb::path(a).filename() == "Clean.xml");
    fs_pb::remove_all(dir);
}

TEST_CASE("colliding_sanitised_names_get_distinct_files") {
    const auto dir = freshTmpDir("coll");
    pb::ExportService svc;
    const auto p1 = svc.exportPreset(namedPreset("A/B"), {exportTrack(-18.f)}, dir.string());
    const auto p2 = svc.exportPreset(namedPreset("A_B"), {exportTrack(-18.f)}, dir.string());
    const auto p3 = svc.exportPreset(namedPreset("\xC3\x89t\xC3\xA9"), {exportTrack(-18.f)}, dir.string());
    const auto p4 = svc.exportPreset(namedPreset("\xC3\x94t\xC3\xA9"), {exportTrack(-18.f)}, dir.string());
    CHECK(p1 != p2);
    CHECK(p3 != p4);
    CHECK(p1 != p3);
    for (const auto& p : {p1, p2, p3, p4}) {
        CHECK(fs_pb::exists(p));
        for (const char c : fs_pb::path(p).stem().string())
            CHECK((std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-'));
    }
    CHECK(an::PresetIO::load(p1)->name == "A/B");
    CHECK(an::PresetIO::load(p2)->name == "A_B");
    fs_pb::remove_all(dir);
}

TEST_CASE("existing_file_of_a_different_preset_is_not_overwritten") {
    const auto dir = freshTmpDir("case");
    pb::ExportService svc;
    const auto p1 = svc.exportPreset(namedPreset("Rock"), {exportTrack(-18.f)}, dir.string());
    // Simulate a case-insensitive clash: a file already named like the clean
    // stem but holding another preset.
    auto other = an::PresetIO::load(p1);
    other->name = "ROCK";
    REQUIRE(an::PresetIO::save(*other, p1));
    const auto p2 = svc.exportPreset(namedPreset("Rock"), {exportTrack(-18.f)}, dir.string());
    CHECK(p2 != p1);
    CHECK(an::PresetIO::load(p1)->name == "ROCK");
    CHECK(an::PresetIO::load(p2)->name == "Rock");
    fs_pb::remove_all(dir);
}

TEST_CASE("sanitise_handles_long_reserved_and_dot_names") {
    CHECK(pb::ExportService::sanitiseFileName(std::string(300, 'a')).size() <= 100 + 1 + 9);
    CHECK(pb::ExportService::sanitiseFileName("CON" + std::string(300, 'a')).size() <= 100 + 1 + 9);
    {
        const auto s = pb::ExportService::sanitiseFileName("name...");
        CHECK(s.back() != '.');
        CHECK(s != "name");
    }
    for (const char* n : {"CON", "nul", "com1", "LPT9", "aux.txt", ".hidden"}) {
        const auto s = pb::ExportService::sanitiseFileName(n);
        CHECK_MESSAGE(s.front() == '_', n);
        CHECK_MESSAGE(s != n, n);
    }
    CHECK(pb::ExportService::sanitiseFileName("COM10") == "COM10");
}

TEST_CASE("exportPresetTo_writes_v2_fields_at_explicit_path") {
    const auto dir = freshTmpDir("to");
    auto t = exportTrack(-18.f);
    t.analysis.integratedLufs = -12.f;
    t.analysis.truePeakDbtp = -1.f;
    pb::ExportService svc;
    const auto target = (dir / "sub" / "custom name.xml").string();
    CHECK(svc.exportPresetTo(namedPreset("X"), {t}, target) == target);
    const auto loaded = an::PresetIO::load(target);
    REQUIRE(loaded.has_value());
    REQUIRE(loaded->integratedLufs.has_value());
    CHECK(*loaded->integratedLufs == doctest::Approx(-12.f));
    REQUIRE(loaded->truePeakDbtp.has_value());
    CHECK(*loaded->truePeakDbtp == doctest::Approx(-1.f));
    fs_pb::remove_all(dir);
}

TEST_CASE("fnv1a64_known_vectors") {
    CHECK(pb::ExportService::fnv1a64("") == 0xcbf29ce484222325ULL);
    CHECK(pb::ExportService::fnv1a64("a") == 0xaf63dc4c8601ec8cULL);
}

TEST_CASE("unparseable_file_at_target_is_preserved") {
    const auto dir = freshTmpDir("garbage");
    fs_pb::create_directories(dir);
    const std::string garbage = "<not a preset";
    const auto target = dir / "Rock.xml";
    { std::ofstream(target, std::ios::binary) << garbage; }
    pb::ExportService svc;
    const auto p = svc.exportPreset(namedPreset("Rock"), {exportTrack(-18.f)}, dir.string());
    CHECK(fs_pb::path(p) != target);
    CHECK(readFileStr(target.string()) == garbage);
    CHECK(an::PresetIO::load(p)->name == "Rock");
    fs_pb::remove_all(dir);
}

TEST_CASE("double_clash_throws_and_overwrites_nothing") {
    const auto dir = freshTmpDir("dbl");
    fs_pb::create_directories(dir);
    const std::string garbage = "garbage";
    const auto base = dir / "Rock.xml";
    { std::ofstream(base, std::ios::binary) << garbage; }
    pb::ExportService svc;
    const auto first = svc.exportPreset(namedPreset("Rock"), {exportTrack(-18.f)}, dir.string());
    // Corrupt the hashed file too: both candidates are now unusable.
    { std::ofstream(first, std::ios::binary) << garbage; }
    CHECK_THROWS_AS(svc.exportPreset(namedPreset("Rock"), {exportTrack(-18.f)}, dir.string()),
                    std::runtime_error);
    CHECK(readFileStr(base.string()) == garbage);
    CHECK(readFileStr(first) == garbage);
    fs_pb::remove_all(dir);
}
