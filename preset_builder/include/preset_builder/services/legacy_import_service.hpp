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
    bool        alreadyImported = false; // refused: a previous import exists (see force)
    std::string error;                   // non-empty = import failed, target untouched
};

// One-shot, read-only import of the legacy Python preset-builder database.
// Track identity becomes the file_hash; every imported track is flagged
// needsReanalysis. The whole import runs in one transaction on `target`.
//
// One-shot: once any `legacy-<id>` preset exists in the target, import()
// refuses (alreadyImported + error) unless `force` is set. A forced run only
// ADDS: legacy presets whose id is not in the target yet, with their links and
// the tracks they need. It never rewrites or deletes anything, so later edits
// (renamed presets, removed members, deleted or superseded tracks) survive.
class LegacyImportService {
public:
    explicit LegacyImportService(Database& target) : target_(target) {}

    // $XDG_CONFIG_HOME/MixAdvice/preset_builder.db when XDG_CONFIG_HOME is
    // set, else ~/.config/MixAdvice/preset_builder.db.
    static std::string defaultLegacyPath();

    // True when a previous legacy import left `legacy-` presets in the target.
    static bool alreadyImported(const PresetRepository& presets);

    ImportReport import(const std::string& legacyDbPath, TrackRepository& tracks,
                        PresetRepository& presets,
                        std::function<void(int)> progress = {},
                        bool force = false) const;

private:
    Database& target_;
};

} // namespace pb
