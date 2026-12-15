#include "preset_builder/adapters/database.hpp"
#include "preset_builder/adapters/sqlite_preset_repository.hpp"
#include "preset_builder/adapters/sqlite_track_repository.hpp"
#include "preset_builder/services/supersede_service.hpp"

#include <doctest.h>

#include <algorithm>

using namespace pb;

namespace {

Track makeTrack(const std::string& id, const std::string& title, const std::string& artist,
                Codec codec, double duration) {
    Track t;
    t.id.hash     = id;
    t.path        = "/music/" + id + (codec == Codec::Lossless ? ".flac" : ".mp3");
    t.addedAt     = "2026-01-01T00:00:00Z";
    t.codec       = codec;
    t.durationSec = duration;
    if (!title.empty())  t.metadata.title  = title;
    if (!artist.empty()) t.metadata.artist = artist;
    return t;
}

struct Fixture {
    Database db{":memory:"};
    SqliteTrackRepository  tracks{db};
    SqlitePresetRepository presets{db};
    SupersedeService       svc;

    Track add(const Track& t) { tracks.save(t); return t; }

    void addPreset(const std::string& id, std::vector<std::string> members) {
        Preset p;
        p.id.uuid   = id;
        p.name      = id;
        p.createdAt = "2026-01-01T00:00:00Z";
        for (auto& m : members) p.trackIds.push_back(TrackId{m});
        presets.save(p);
    }
    std::vector<std::string> members(const std::string& id) {
        std::vector<std::string> out;
        const auto p = presets.find(PresetId{id});
        for (const auto& t : p->trackIds) out.push_back(t.hash);
        std::sort(out.begin(), out.end());
        return out;
    }
};

} // namespace

TEST_CASE("finds_lossy_twin_within_3s") {
    Fixture f;
    f.add(makeTrack("old", "Song", "Band", Codec::Lossy, 180.0));
    const auto fresh = f.add(makeTrack("new", "Song", "Band", Codec::Lossless, 182.9));
    const auto c = f.svc.findCandidates(fresh, f.tracks);
    REQUIRE(c.size() == 1);
    CHECK(c[0].id.hash == "old");
}

TEST_CASE("ignores_duration_gap_over_3s") {
    Fixture f;
    f.add(makeTrack("old", "Song", "Band", Codec::Lossy, 180.0));
    const auto fresh = f.add(makeTrack("new", "Song", "Band", Codec::Lossless, 183.5));
    CHECK(f.svc.findCandidates(fresh, f.tracks).empty());
}

TEST_CASE("ignores_missing_title_or_artist") {
    Fixture f;
    f.add(makeTrack("old1", "", "", Codec::Lossy, 180.0));
    f.add(makeTrack("old2", "Song", "", Codec::Lossy, 180.0));
    f.add(makeTrack("old3", "", "Band", Codec::Lossy, 180.0));
    for (const auto& fresh : {makeTrack("n1", "", "", Codec::Lossless, 180.0),
                              makeTrack("n2", "Song", "", Codec::Lossless, 180.0),
                              makeTrack("n3", "", "Band", Codec::Lossless, 180.0)})
        CHECK(f.svc.findCandidates(f.add(fresh), f.tracks).empty());
}

TEST_CASE("case_insensitive_match") {
    Fixture f;
    f.add(makeTrack("old", "SONG title", "the BAND", Codec::Lossy, 180.0));
    const auto fresh = f.add(makeTrack("new", "Song Title", "The Band", Codec::Lossless, 180.0));
    CHECK(f.svc.findCandidates(fresh, f.tracks).size() == 1);
}

TEST_CASE("lossy_new_track_has_no_candidates") {
    Fixture f;
    f.add(makeTrack("old", "Song", "Band", Codec::Lossy, 180.0));
    const auto fresh = f.add(makeTrack("new", "Song", "Band", Codec::Lossy, 180.0));
    CHECK(f.svc.findCandidates(fresh, f.tracks).empty());
}

TEST_CASE("candidates_exclude_lossless_and_self") {
    Fixture f;
    f.add(makeTrack("other", "Song", "Band", Codec::Lossless, 180.0));
    const auto fresh = f.add(makeTrack("new", "Song", "Band", Codec::Lossless, 180.0));
    CHECK(f.svc.findCandidates(fresh, f.tracks).empty());
}

TEST_CASE("apply_moves_preset_memberships_and_deletes_old") {
    Fixture f;
    f.add(makeTrack("old", "Song", "Band", Codec::Lossy, 180.0));
    f.add(makeTrack("new", "Song", "Band", Codec::Lossless, 180.0));
    f.add(makeTrack("x", "Other", "Band", Codec::Lossy, 100.0));
    f.addPreset("p1", {"old", "x"});
    f.addPreset("p2", {"old"});
    f.addPreset("p3", {"x"});

    f.svc.apply(TrackId{"old"}, TrackId{"new"}, f.tracks, f.presets);

    CHECK(!f.tracks.find(TrackId{"old"}).has_value());
    CHECK(f.tracks.find(TrackId{"new"}).has_value());
    CHECK(f.members("p1") == std::vector<std::string>{"new", "x"});
    CHECK(f.members("p2") == std::vector<std::string>{"new"});
    CHECK(f.members("p3") == std::vector<std::string>{"x"});
}

TEST_CASE("apply_does_not_duplicate_when_both_already_in_preset") {
    Fixture f;
    f.add(makeTrack("old", "Song", "Band", Codec::Lossy, 180.0));
    f.add(makeTrack("new", "Song", "Band", Codec::Lossless, 180.0));
    f.addPreset("p1", {"old", "new"});

    f.svc.apply(TrackId{"old"}, TrackId{"new"}, f.tracks, f.presets);

    CHECK(f.members("p1") == std::vector<std::string>{"new"});
    CHECK(!f.tracks.find(TrackId{"old"}).has_value());
}
