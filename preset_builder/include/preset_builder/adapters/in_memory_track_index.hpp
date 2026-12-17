#pragma once

#include "preset_builder/ports/track_index.hpp"

#include <vector>

namespace pb {

// Brute-force index over an in-memory catalogue, using SimilarityService::distance.
// The centroid is a synthetic TrackAnalysis (mean of the seeds' fields); an
// optional dimension is present in it only when every seed has it.
class InMemoryTrackIndex : public TrackIndex {
public:
    explicit InMemoryTrackIndex(std::vector<Track> tracks);

    std::vector<Neighbor> nearestToSelection(
        const std::vector<TrackId>& seeds, size_t k) const override;

private:
    std::vector<Track> tracks_;
};

} // namespace pb
