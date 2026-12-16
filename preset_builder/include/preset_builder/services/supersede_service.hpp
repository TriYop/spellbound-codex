#pragma once

#include "preset_builder/domain/track.hpp"
#include "preset_builder/ports/preset_repository.hpp"
#include "preset_builder/ports/track_repository.hpp"

#include <vector>

namespace pb {

struct SupersedePair {
    Track oldLossy;
    Track newLossless;
};

// Lets a newly added lossless file replace a lossy twin already in the library.
// Detection is advisory only (ingest never replaces anything itself); the
// replacement happens solely when the caller confirms via apply().
// Tracks whose title/artist come from the file name (MetadataSource::filename)
// are never proposed, neither as the old track nor as the new one.
class SupersedeService {
public:
    // Lossy tracks that look like the same recording as `newLossless`: same
    // title and artist (case-insensitive, both required) and a duration within
    // 3 s. Empty unless newLossless.codec == Codec::Lossless.
    std::vector<Track> findCandidates(const Track& newLossless,
                                      const TrackRepository& tracks) const;

    // One pair per lossy track across the library (read-only); with several
    // lossless twins the smallest hash wins, so pairs never conflict.
    std::vector<SupersedePair> findAllPairs(const TrackRepository& tracks) const;

    // Moves every preset membership of `oldLossy` to `newLossless` (no
    // duplicates), then deletes `oldLossy`. Both must already be stored.
    void apply(const TrackId& oldLossy, const TrackId& newLossless,
               TrackRepository& tracks, PresetRepository& presets) const;
};

} // namespace pb
