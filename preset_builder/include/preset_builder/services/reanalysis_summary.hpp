#pragma once

#include "preset_builder/services/reanalysis_service.hpp"

#include <string>

namespace pb {

// Number of tracks still pending after the run (missing + changed + failed).
inline int pendingCount(const ReanalysisReport& r) {
    return r.missingFile + r.hashMismatch + r.failed;
}

// French, human-readable report shared by the CLI and the GUI: counts, the
// "N pistes restent en attente" line, and the path lists (first 20 + "… N autres").
std::string summarize(const ReanalysisReport& report);

} // namespace pb
