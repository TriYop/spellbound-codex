#pragma once

#include "preset_builder/ports/track_repository.hpp"

#include <atomic>
#include <functional>
#include <string>
#include <vector>

namespace pb {

struct ReanalysisReport {
    int done         = 0;  // tracks successfully re-analysed and written
    int missingFile  = 0;  // file gone: track left untouched, still pending
    int hashMismatch = 0;  // file content differs from TrackId::hash: left untouched
    int failed       = 0;  // unreadable / write error: left untouched
    bool cancelled   = false;  // the cancel flag was set by the end of the run
    std::vector<std::string> missingPaths;    // paths counted in missingFile
    std::vector<std::string> mismatchPaths;   // paths counted in hashMismatch
    std::vector<std::string> failedMessages;  // "<path>: <reason>" per failure
};

// Re-analyses every track flagged needs_reanalysis. Resumable: a track is only
// written (atomically, one transaction each) once fully computed, so a
// cancelled or crashed run leaves the remaining tracks pending for the next.
// Computation runs on `jobs` workers (0 = hardware_concurrency); DB access is serialised.
class ReanalysisService {
public:
    // progress(done, total) counts every processed pending track (success or
    // not) and is called serially; an exception thrown by it is swallowed. Setting `cancel` stops promptly.
    ReanalysisReport run(TrackRepository& repo,
                         std::function<void(int done, int total)> progress,
                         const std::atomic<bool>& cancel,
                         unsigned jobs = 0) const;
};

} // namespace pb
