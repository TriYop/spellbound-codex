#pragma once

#include "preset_builder/adapters/database.hpp"
#include "preset_builder/ports/preset_repository.hpp"
#include "preset_builder/ports/track_repository.hpp"

#include <functional>
#include <string>

namespace pb {

struct ImportReport {
    int         tracks = 0;              // tracks added to the target
    int         presets = 0;             // presets written
    int         links = 0;               // preset-track links written
    int         skippedDuplicates = 0;   // tracks whose hash was already present
    int         skippedNoHash = 0;       // legacy tracks without a file_hash
    std::string error;                   // non-empty = import failed, target untouched
};

// One-shot, read-only import of the legacy Python preset-builder database.
// Track identity becomes the file_hash; every imported track is flagged
// needsReanalysis. The whole import runs in one transaction on `target`.
class LegacyImportService {
public:
    explicit LegacyImportService(Database& target) : target_(target) {}

    static std::string defaultLegacyPath();  // ~/.config/MixAdvice/preset_builder.db

    ImportReport import(const std::string& legacyDbPath, TrackRepository& tracks,
                        PresetRepository& presets,
                        std::function<void(int)> progress = {}) const;

private:
    Database& target_;
};

} // namespace pb
