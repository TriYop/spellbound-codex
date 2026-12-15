#pragma once

#include "preset_builder/domain/track.hpp"

#include <cstddef>
#include <vector>

namespace pb {

struct Neighbor {
    TrackId id;
    float   distToCentroid    = 0;
    float   distToNearestSeed = 0;
};

// Port: neighbour search around a selection of seed tracks.
class TrackIndex {
public:
    virtual ~TrackIndex() = default;

    // Up to k catalogue tracks (seeds excluded) closest to the centroid of
    // the seeds, ascending by distToCentroid.
    virtual std::vector<Neighbor> nearestToSelection(
        const std::vector<TrackId>& seeds, size_t k) const = 0;
};

} // namespace pb
