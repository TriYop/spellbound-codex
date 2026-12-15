#include "preset_builder/adapters/in_memory_track_index.hpp"

#include <doctest.h>

#include <string>
#include <vector>

using pb::InMemoryTrackIndex;
using pb::Neighbor;
using pb::Track;
using pb::TrackId;

// A track whose only varying dimension is band-0 transient crest (dB).
// distance between two such tracks = |dx| / 20.
static Track trackAt(const std::string& hash, float x) {
    Track t;
    t.id.hash = hash;
    t.analysis.bandTransientDb[0] = x;
    return t;
}

static std::vector<Track> catalog() {
    return {trackAt("s1", -1.f), trackAt("s2", 0.f), trackAt("s3", 1.f),
            trackAt("c1", 0.1f), trackAt("c2", 0.5f), trackAt("c3", 2.f)};
}

TEST_CASE("centroid_query_ranks_by_distance_to_mean") {
    InMemoryTrackIndex idx(catalog());
    auto r = idx.nearestToSelection({{"s1"}, {"s2"}, {"s3"}}, 10);
    REQUIRE(r.size() == 3);
    CHECK(r[0].id.hash == "c1");
    CHECK(r[1].id.hash == "c2");
    CHECK(r[2].id.hash == "c3");
    CHECK(r[0].distToCentroid == doctest::Approx(0.1f / 20.f));
    CHECK(r[2].distToCentroid == doctest::Approx(2.f / 20.f));
}

TEST_CASE("seeds_excluded_from_results") {
    InMemoryTrackIndex idx(catalog());
    for (const auto& n : idx.nearestToSelection({{"s1"}, {"s2"}, {"s3"}}, 10))
        CHECK(n.id.hash[0] == 'c');
}

TEST_CASE("single_seed_equals_nearest_neighbour") {
    InMemoryTrackIndex idx(catalog());
    auto r = idx.nearestToSelection({{"s2"}}, 1);
    REQUIRE(r.size() == 1);
    CHECK(r[0].id.hash == "c1");  // 0.1 from s2; s1/s3 are 1.0 away
    CHECK(r[0].distToCentroid == doctest::Approx(r[0].distToNearestSeed));
}

TEST_CASE("empty_seeds_returns_empty") {
    InMemoryTrackIndex idx(catalog());
    CHECK(idx.nearestToSelection({}, 5).empty());
    CHECK(idx.nearestToSelection({{"nope"}}, 5).empty());
    CHECK(idx.nearestToSelection({{"s1"}}, 0).empty());
}

TEST_CASE("k_larger_than_catalog_returns_all") {
    InMemoryTrackIndex idx(catalog());
    CHECK(idx.nearestToSelection({{"s1"}}, 100).size() == 5);
    CHECK(idx.nearestToSelection({{"s1"}}, 2).size() == 2);
}

TEST_CASE("dist_to_nearest_seed_is_reported") {
    InMemoryTrackIndex idx(catalog());
    auto r = idx.nearestToSelection({{"s1"}, {"s2"}, {"s3"}}, 10);
    REQUIRE(r.size() == 3);
    CHECK(r[0].distToNearestSeed == doctest::Approx(0.1f / 20.f));  // c1 -> s2
    CHECK(r[1].distToNearestSeed == doctest::Approx(0.5f / 20.f));  // c2 -> s2 / s3
    CHECK(r[2].distToNearestSeed == doctest::Approx(1.f / 20.f));   // c3 -> s3
}

TEST_CASE("optional_dimension_used_only_when_all_seeds_and_candidate_have_it") {
    Track s1 = trackAt("s1", 0.f), s2 = trackAt("s2", 0.f);
    s1.analysis.plrDb = 10.f;           // s2 lacks PLR => centroid has none
    Track c  = trackAt("c", 0.f);
    c.analysis.plrDb = 30.f;
    InMemoryTrackIndex idx({s1, s2, c});
    auto r = idx.nearestToSelection({{"s1"}, {"s2"}}, 5);
    REQUIRE(r.size() == 1);
    CHECK(r[0].distToCentroid == doctest::Approx(0.f));
}
