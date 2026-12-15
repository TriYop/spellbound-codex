#pragma once

#include "preset_builder/domain/track.hpp"

#include <functional>
#include <string>
#include <vector>

namespace pb {

struct SimilarityGroup {
    std::vector<Track> tracks;
    std::string        suggestedName;  // derived from metadata
};

class SimilarityService {
public:
    // Normalized Euclidean distance across all 23 analysis dimensions.
    // Each dimension is normalized by a typical-range divisor before squaring.
    // Returns 0.0f for identical analyses; max theoretical ≈ 4.8.
    // Optional dimensions (band width, PLR, LRA>0, integrated LUFS) add one
    // normalized term each, only when both analyses have them.
    static float distance(const TrackAnalysis& a, const TrackAnalysis& b);

    // Threshold-based connected-component clustering (single-linkage via union-find).
    // Returns groups with >= 2 tracks, sorted largest-first.
    // threshold: two tracks are connected when their distance < threshold.
    //   ≈ 0.30  — truly identical mastering treatment
    //   ≈ 0.60  — same preset works well  (recommended default)
    //   ≈ 0.90  — acceptable result, broader groups
    //   > 1.50  — very loose; spans clearly different music styles
    // progress: optional callback invoked with 0–100 as work proceeds.
    std::vector<SimilarityGroup> discover(
        const std::vector<Track>& tracks,
        float threshold,
        std::function<void(int)> progress = {}) const;

    // Suggest a preset name for a group of tracks based on their metadata.
    // Falls back to "Group N" (1-indexed fallback parameter) when no metadata.
    static std::string suggestName(const std::vector<Track>& tracks, int fallbackN = 1);
};

} // namespace pb
