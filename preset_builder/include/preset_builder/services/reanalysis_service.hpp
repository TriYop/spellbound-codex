#pragma once

#include "preset_builder/ports/track_repository.hpp"

#include <atomic>
#include <functional>

namespace pb {

struct ReanalysisReport {
    int done         = 0;  // tracks successfully re-analysed and written
    int missingFile  = 0;  // file gone: track left untouched, still pending
    int hashMismatch = 0;  // file content differs from TrackId::hash: left untouched
    int failed       = 0;  // unreadable / write error: left untouched
};

// Re-analyses every track flagged needs_reanalysis. Resumable: a track is only
// written (atomically, one transaction each) once fully computed, so a
// cancelled or crashed run leaves the remaining tracks pending for the next.
// Computation runs on hardware_concurrency workers; DB access is serialised.
class ReanalysisService {
public:
    // progress(done, total) counts every processed pending track (success or
    // not) and is called serially. Setting `cancel` stops promptly.
    ReanalysisReport run(TrackRepository& repo,
                         std::function<void(int done, int total)> progress,
                         const std::atomic<bool>& cancel) const;
};

} // namespace pb
