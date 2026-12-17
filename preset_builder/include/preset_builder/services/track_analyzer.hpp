#pragma once

#include "preset_builder/domain/track.hpp"

#include "mastertweak/io.hpp"

namespace pb {

// The single place turning a decoded file into a stored TrackAnalysis:
// mt::analyseFile() snapshot (including the enriched LUFS / PLR / true-peak /
// band-width fields), plus the codec correction on band levels for lossy sources.
TrackAnalysis analyseAudio(const mt::AudioFile& audio);

// Duration in seconds (0 when the sample rate is unknown).
double durationSeconds(const mt::AudioFile& audio);

} // namespace pb
