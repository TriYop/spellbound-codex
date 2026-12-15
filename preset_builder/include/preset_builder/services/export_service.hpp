#pragma once

#include "preset_builder/domain/preset.hpp"

#include <string>
#include <vector>

namespace pb {

class ExportService {
public:
    // Writes MixAdvice-compatible XML to outputPath.
    // Throws std::runtime_error if the file cannot be written.
    void exportXml(const Preset& preset,
                   const PresetStats& stats,
                   const std::string& outputPath) const;

    // Aggregates `tracks` (PresetStats for the historic fields, mean over the
    // tracks that have a value for the optional v2 fields), writes a schema 2.0
    // preset into `dir` (created if absent) as "<sanitised name>.xml" via
    // Common's atomic PresetIO::save, and returns the path written.
    // Throws std::runtime_error on failure.
    std::string exportPreset(const Preset& preset,
                             const std::vector<Track>& tracks,
                             const std::string& dir) const;

    // [A-Za-z0-9._-] kept, everything else '_'; never empty, "." or "..".
    static std::string sanitiseFileName(const std::string& name);
};

} // namespace pb
