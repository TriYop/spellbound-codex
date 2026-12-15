#pragma once

#include "preset_builder/domain/preset.hpp"

#include <cstdint>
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

    // Same aggregation and atomic write, to an explicit file path (parent dir
    // created if absent). Returns filePath.
    std::string exportPresetTo(const Preset& preset,
                               const std::vector<Track>& tracks,
                               const std::string& filePath) const;

    // File stem (no extension) made of [A-Za-z0-9._-] only, max ~100 chars
    // plus suffix. Names already clean are kept as is; whenever sanitising
    // changed anything (replaced/UTF-8 chars, truncation, leading dot, Windows
    // reserved name, empty) "-" + 8 hex chars of FNV-1a(original name) is
    // appended so distinct names map to distinct files.
    static std::string sanitiseFileName(const std::string& name);

    // FNV-1a 64-bit hash of the bytes of `s` (used for the file-name suffix).
    static std::uint64_t fnv1a64(const std::string& s);
};

} // namespace pb
