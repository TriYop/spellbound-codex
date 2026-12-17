#include "preset_builder/adapters/database.hpp"
#include "preset_builder/adapters/sqlite_preset_repository.hpp"
#include "preset_builder/adapters/sqlite_track_repository.hpp"
#include "preset_builder/services/supersede_service.hpp"

#include <doctest.h>

#include <algorithm>
#include <stdexcept>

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
    t.metadata.source = MetadataSource::embedded_tags;  // filename-derived never matches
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

TEST_CASE("apply_same_id_is_refused_and_changes_nothing") {
    Fixture f;
    f.add(makeTrack("a", "Song", "Band", Codec::Lossy, 180.0));
    f.addPreset("p1", {"a"});
    CHECK_THROWS_AS(f.svc.apply(TrackId{"a"}, TrackId{"a"}, f.tracks, f.presets),
                    std::invalid_argument);
    CHECK(f.tracks.find(TrackId{"a"}).has_value());
    CHECK(f.members("p1") == std::vector<std::string>{"a"});
}

TEST_CASE("apply_preconditions_throw_and_mutate_nothing") {
    Fixture f;
    f.add(makeTrack("old", "Song", "Band", Codec::Lossy, 180.0));
    f.add(makeTrack("new", "Song", "Band", Codec::Lossless, 180.0));
    f.add(makeTrack("lossy2", "Song", "Band", Codec::Lossy, 180.0));
    f.addPreset("p1", {"old"});
    auto unchanged = [&] {
        CHECK(f.tracks.find(TrackId{"old"}).has_value());
        CHECK(f.members("p1") == std::vector<std::string>{"old"});
    };
    CHECK_THROWS_AS(f.svc.apply(TrackId{"ghost"}, TrackId{"new"}, f.tracks, f.presets), std::invalid_argument);
    CHECK_THROWS_AS(f.svc.apply(TrackId{"old"}, TrackId{"ghost"}, f.tracks, f.presets), std::invalid_argument);
    CHECK_THROWS_AS(f.svc.apply(TrackId{"new"}, TrackId{"old"}, f.tracks, f.presets), std::invalid_argument);
    CHECK_THROWS_AS(f.svc.apply(TrackId{"old"}, TrackId{"lossy2"}, f.tracks, f.presets), std::invalid_argument);
    unchanged();
}

TEST_CASE("candidates_need_known_durations_on_both_sides") {
    Fixture f;
    f.add(makeTrack("old0", "Song", "Band", Codec::Lossy, 0.0));
    f.add(makeTrack("old", "Song2", "Band", Codec::Lossy, 2.0));
    CHECK(f.svc.findCandidates(f.add(makeTrack("n0", "Song", "Band", Codec::Lossless, 0.0)),
                               f.tracks).empty());
    CHECK(f.svc.findCandidates(f.add(makeTrack("n1", "Song", "Band", Codec::Lossless, 1.0)),
                               f.tracks).empty());  // old0 has unknown duration
    CHECK(f.svc.findCandidates(f.add(makeTrack("n2", "Song2", "Band", Codec::Lossless, 0.0)),
                               f.tracks).empty());  // new has unknown duration
}

TEST_CASE("multiple_candidates_are_returned_in_deterministic_order") {
    Fixture f;
    Track b = makeTrack("b", "Song", "Band", Codec::Lossy, 180.0); b.addedAt = "2026-02-01T00:00:00Z";
    Track a = makeTrack("a", "Song", "Band", Codec::Lossy, 181.0); a.addedAt = "2026-02-01T00:00:00Z";
    Track c = makeTrack("c", "Song", "Band", Codec::Lossy, 179.0); c.addedAt = "2026-01-01T00:00:00Z";
    f.add(b); f.add(a); f.add(c);
    const auto r = f.svc.findCandidates(f.add(makeTrack("new", "Song", "Band", Codec::Lossless, 180.0)),
                                        f.tracks);
    REQUIRE(r.size() == 3);
    CHECK(r[0].id.hash == "c");
    CHECK(r[1].id.hash == "a");
    CHECK(r[2].id.hash == "b");
}

TEST_CASE("replaceTrackInPresets_moves_directly_and_rolls_back_when_target_missing") {
    Fixture f;
    f.add(makeTrack("old", "S", "B", Codec::Lossy, 10.0));
    f.add(makeTrack("new", "S", "B", Codec::Lossless, 10.0));
    f.addPreset("p1", {"old"});
    f.addPreset("p2", {"old", "new"});
    f.presets.replaceTrackInPresets(TrackId{"old"}, TrackId{"new"});
    CHECK(f.members("p1") == std::vector<std::string>{"new"});
    CHECK(f.members("p2") == std::vector<std::string>{"new"});

    f.addPreset("p3", {"new"});
    CHECK_THROWS(f.presets.replaceTrackInPresets(TrackId{"new"}, TrackId{"ghost"}));
    CHECK(f.members("p3") == std::vector<std::string>{"new"});
    CHECK(f.members("p1") == std::vector<std::string>{"new"});
}

// ── I2: filename-derived metadata is never proposed ──────────────────────────

TEST_CASE("filename_sourced_tracks_are_never_candidates") {
    Fixture f;
    auto byName = makeTrack("old-fn", "Song", "Band", Codec::Lossy, 180.0);
    byName.metadata.source = MetadataSource::filename;
    f.add(byName);
    f.add(makeTrack("old-ac", "Song", "Band", Codec::Lossy, 180.0));
    auto acoustid = makeTrack("old-id", "Song", "Band", Codec::Lossy, 180.0);
    acoustid.metadata.source = MetadataSource::acoustid;
    f.add(acoustid);

    const auto fresh = f.add(makeTrack("new", "Song", "Band", Codec::Lossless, 180.0));
    const auto c = f.svc.findCandidates(fresh, f.tracks);
    REQUIRE(c.size() == 2);
    for (const auto& t : c) CHECK(t.id.hash != "old-fn");

    auto freshByName = makeTrack("new-fn", "Song", "Band", Codec::Lossless, 180.0);
    freshByName.metadata.source = MetadataSource::filename;
    f.add(freshByName);
    CHECK(f.svc.findCandidates(freshByName, f.tracks).empty());
}

TEST_CASE("find_all_pairs_applies_the_source_rule") {
    Fixture f;
    auto lossyFn = makeTrack("a-lossy", "One", "Band", Codec::Lossy, 100.0);
    lossyFn.metadata.source = MetadataSource::filename;
    f.add(lossyFn);
    f.add(makeTrack("a-flac", "One", "Band", Codec::Lossless, 100.0));
    f.add(makeTrack("b-lossy", "Two", "Band", Codec::Lossy, 100.0));
    auto flacFn = makeTrack("b-flac", "Two", "Band", Codec::Lossless, 100.0);
    flacFn.metadata.source = MetadataSource::filename;
    f.add(flacFn);
    f.add(makeTrack("c-lossy", "Three", "Band", Codec::Lossy, 100.0));
    f.add(makeTrack("c-flac", "Three", "Band", Codec::Lossless, 101.0));
    const auto pairs = f.svc.findAllPairs(f.tracks);
    REQUIRE(pairs.size() == 1);
    CHECK(pairs[0].oldLossy.id.hash == "c-lossy");
    CHECK(pairs[0].newLossless.id.hash == "c-flac");
}

// ── I3: findAllPairs is one scan, grouped in memory ──────────────────────────

namespace {

// Counts repository reads; forwards everything to the SQLite repository.
struct CountingRepo : TrackRepository {
    TrackRepository& inner;
    mutable int searches = 0, metadataLookups = 0;
    explicit CountingRepo(TrackRepository& r) : inner(r) {}
    std::optional<Track> find(const TrackId& id) const override { return inner.find(id); }
    std::optional<Track> findByPath(const std::string& p) const override { return inner.findByPath(p); }
    std::vector<Track> search(const TrackFilter& f) const override { ++searches; return inner.search(f); }
    std::vector<Track> findByMetadata(const std::string& t, const std::string& a) const override {
        ++metadataLookups; return inner.findByMetadata(t, a);
    }
    bool existsByBasenameAndSize(const std::string& b, int64_t s) const override {
        return inner.existsByBasenameAndSize(b, s);
    }
    void save(const Track& t) override { inner.save(t); }
    std::vector<Track> listNeedingReanalysis() const override { return inner.listNeedingReanalysis(); }
    void updateAnalysis(const TrackId& id, const TrackAnalysis& a, double d, Codec c) override {
        inner.updateAnalysis(id, a, d, c);
    }
    void remove(const TrackId& id) override { inner.remove(id); }
};

} // namespace

TEST_CASE("find_all_pairs_scans_the_library_once") {
    Fixture f;
    for (int i = 0; i < 20; ++i) {
        const auto n = std::to_string(i);
        f.add(makeTrack("l" + n, "Song " + n, "Band", Codec::Lossy, 100.0 + i));
        f.add(makeTrack("f" + n, "song " + n, "BAND", Codec::Lossless, 101.0 + i));  // case differs
    }
    f.add(makeTrack("far-l", "Far", "Band", Codec::Lossy, 100.0));
    f.add(makeTrack("far-f", "Far", "Band", Codec::Lossless, 103.5));      // > 3 s apart
    f.add(makeTrack("zero-l", "Zero", "Band", Codec::Lossy, 0.0));
    f.add(makeTrack("zero-f", "Zero", "Band", Codec::Lossless, 0.0));      // unknown durations
    CountingRepo repo(f.tracks);
    const auto pairs = f.svc.findAllPairs(repo);
    CHECK(repo.searches == 1);
    CHECK(repo.metadataLookups == 0);
    REQUIRE(pairs.size() == 20);
    for (size_t i = 1; i < pairs.size(); ++i)  // ordered by old lossy hash
        CHECK(pairs[i - 1].oldLossy.id.hash < pairs[i].oldLossy.id.hash);
    for (const auto& p : pairs) CHECK(p.newLossless.id.hash == "f" + p.oldLossy.id.hash.substr(1));
}
