// SqliteTrackRepository persistence guarantees: save() is a true upsert that
// never cascades preset memberships, write failures throw, and number
// (de)serialisation is locale-independent.
#include "legacy_fixture.hpp"

#include "mastertweak/io.hpp"
#include "preset_builder/adapters/database.hpp"
#include "preset_builder/adapters/sqlite_preset_repository.hpp"
#include "preset_builder/adapters/sqlite_track_repository.hpp"
#include "preset_builder/services/ingest_service.hpp"
#include "preset_builder/services/sha256_file.hpp"

#include <doctest.h>
#include <sqlite3.h>

#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;
using legacyfx::CommaLocale;
using legacyfx::TempDir;

namespace {

pb::Track member(const std::string& hash) {
    pb::Track t;
    t.id.hash = hash;
    t.path    = "/music/" + hash + ".flac";
    t.addedAt = "2026-01-01T00:00:00Z";
    t.metadata.title = "Title";
    t.metadata.source = pb::MetadataSource::embedded_tags;
    return t;
}

void addPreset(pb::SqlitePresetRepository& presets, const std::string& id,
               const std::string& trackHash) {
    pb::Preset p;
    p.id.uuid = id;
    p.name = id;
    p.createdAt = "2026-01-01T00:00:00Z";
    p.trackIds.push_back({trackHash});
    presets.save(p);
}

size_t memberCount(pb::SqlitePresetRepository& presets, const std::string& id) {
    return presets.find({id})->trackIds.size();
}

struct NoMetadata : pb::MetadataProvider {
    std::optional<pb::TrackMetadata> lookup(const std::string&) override { return std::nullopt; }
};

std::string writeWav(const fs::path& file) {
    mt::AudioFile a;
    a.numChannels = 2; a.sampleRate = 44100; a.numFrames = 22050; a.bitDepth = 16;
    a.samples.assign(2, std::vector<float>(22050));
    for (int i = 0; i < 22050; ++i)
        a.samples[0][static_cast<size_t>(i)] = a.samples[1][static_cast<size_t>(i)] =
            0.25f * std::sin(6.2831853f * 220.f * static_cast<float>(i) / 44100.f);
    mt::WriteOptions o; o.bitDepth = 16;
    std::string err;
    REQUIRE_MESSAGE(mt::writeAudioFile(file.string(), a, o, &err), err);
    return file.string();
}

} // namespace

TEST_CASE("track save of an existing id keeps its preset memberships") {
    pb::Database db(":memory:");
    pb::SqliteTrackRepository tracks(db);
    pb::SqlitePresetRepository presets(db);
    auto t = member("h1");
    tracks.save(t);
    addPreset(presets, "p1", "h1");
    REQUIRE(memberCount(presets, "p1") == 1);

    t.fileSize = 1234;
    t.metadata.title = "Edited";
    t.addedAt = "2030-01-01T00:00:00Z";  // added_at is preserved on update
    tracks.save(t);

    CHECK(memberCount(presets, "p1") == 1);
    const auto r = tracks.find({"h1"});
    REQUIRE(r.has_value());
    CHECK(r->fileSize == 1234);
    CHECK(r->metadata.title == "Edited");
    CHECK(r->addedAt == "2026-01-01T00:00:00Z");
}

TEST_CASE("metadata edit (BrowseTab path) keeps preset memberships") {
    pb::Database db(":memory:");
    pb::SqliteTrackRepository tracks(db);
    pb::SqlitePresetRepository presets(db);
    tracks.save(member("h1"));
    addPreset(presets, "p1", "h1");

    auto t = *tracks.find({"h1"});  // the GUI edits a loaded track, then saves it
    t.metadata.genre = "Jazz";
    t.metadata.artist = "Someone";
    tracks.save(t);

    CHECK(memberCount(presets, "p1") == 1);
    CHECK(tracks.find({"h1"})->metadata.genre == "Jazz");
}

TEST_CASE("ingest file_size backfill keeps preset memberships") {
    TempDir d;
    const auto wav = writeWav(d.path / "song.wav");
    pb::Database db(":memory:");
    pb::SqliteTrackRepository tracks(db);
    pb::SqlitePresetRepository presets(db);
    pb::Track legacy = member(pb::sha256File(wav));
    legacy.path = "/old/location/renamed.wav";  // basename differs: pre-hash check misses
    legacy.fileSize = 0;                        // legacy-imported: no size yet
    tracks.save(legacy);
    addPreset(presets, "p1", legacy.id.hash);

    NoMetadata meta;
    const auto rep = pb::IngestService{}.ingest(d.path.string(), tracks, meta);
    CHECK(rep.skipped == 1);
    CHECK(rep.added == 0);
    CHECK(memberCount(presets, "p1") == 1);
    CHECK(tracks.find(legacy.id)->fileSize == static_cast<int64_t>(fs::file_size(wav)));
}

TEST_CASE("track save throws when a write step fails") {
    pb::Database db(":memory:");
    pb::SqliteTrackRepository tracks(db);
    REQUIRE(sqlite3_exec(db.handle(),
        "CREATE TRIGGER fail_meta BEFORE INSERT ON track_metadata"
        " BEGIN SELECT RAISE(ABORT, 'boom'); END;", nullptr, nullptr, nullptr) == SQLITE_OK);
    CHECK_THROWS_AS(tracks.save(member("h1")), std::runtime_error);
    // Atomic: the tracks row of the failed save is not left behind either.
    CHECK_FALSE(tracks.find({"h1"}).has_value());
}

TEST_CASE("band arrays round-trip floats exactly under a comma-decimal locale") {
    CommaLocale loc;
    if (!loc.active) { MESSAGE("no comma-decimal locale installed: locale part skipped"); }
    pb::Database db(":memory:");
    pb::SqliteTrackRepository repo(db);
    auto t = member("exact");
    t.analysis.bandRmsDb       = {-23.43f, -18.4f, -0.123456789f, 1.f / 3.f, -60.f, 0.f, 12.5f};
    t.analysis.bandCorr        = {0.65f, -0.1f, 1.f, 0.999999f, 0.5f, 0.25f, 0.125f};
    t.analysis.bandTransientDb = {10.1f, 11.2f, 12.3f, 13.4f, 14.5f, 15.6f, 16.7f};
    repo.save(t);
    const auto r = repo.find({"exact"});
    REQUIRE(r.has_value());
    CHECK(r->analysis.bandRmsDb == t.analysis.bandRmsDb);
    CHECK(r->analysis.bandCorr == t.analysis.bandCorr);
    CHECK(r->analysis.bandTransientDb == t.analysis.bandTransientDb);
}

TEST_CASE("band arrays: existing 6-digit JSON with spaces still reads") {
    CommaLocale loc;
    pb::Database db(":memory:");
    pb::SqliteTrackRepository repo(db);
    repo.save(member("old"));
    REQUIRE(sqlite3_exec(db.handle(),
        "UPDATE track_analysis SET band_rms_db = '[-8.85168,-13.7797, -20.1695,-17.5441,"
        "-20.4461,-20.1642,-36.4443]' WHERE track_id = 'old';",
        nullptr, nullptr, nullptr) == SQLITE_OK);
    const auto r = repo.find({"old"});
    REQUIRE(r.has_value());
    CHECK(r->analysis.bandRmsDb[0] == doctest::Approx(-8.85168f));
    CHECK(r->analysis.bandRmsDb[2] == doctest::Approx(-20.1695f));
    CHECK(r->analysis.bandRmsDb[6] == doctest::Approx(-36.4443f));
}
