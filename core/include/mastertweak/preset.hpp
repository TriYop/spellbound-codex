#pragma once

#include "mastertweak/analysis.hpp"  // for kNumBands

#include "audioplugins/common/analysis/SpellboundPaths.h"

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace mt {

struct PresetData {
    std::string name;
    std::string description;

    // Band order: Sub, Lows, Lo-Mid, Mids, Hi-Mid, Highs, Air  (matches MixAdvice)
    static constexpr int kNumBands = AnalysisSnapshot::kNumBands;

    std::array<float, kNumBands> bandRmsDb       {};   // target per-band RMS (dBFS)
    std::array<float, kNumBands> bandMinCorr      {};   // minimum acceptable L/R correlation
    std::array<float, kNumBands> bandTransientDb  {};   // expected crest factor (dB)
    float overallRmsDb   = -18.f;
    float overallMinCorr =   0.6f;
};

// Load a single preset from an XML file (MixAdvice schema).
std::optional<PresetData> loadPreset(const std::string& xmlPath,
                                      std::string* errOut = nullptr);

// Scan a directory for *.xml presets, return all successfully parsed ones.
std::vector<PresetData> loadPresetsFromDir(const std::string& dirPath);

// Resolve a preset by name or path:
//   1. If name contains '/' or ends in '.xml' -> treat as literal path
//   2. Look the name up in the Spellbound preset library
//      (loadPresetLibrary: legacy dir < system dir < user dir; user wins)
//   3. Fall back to "<name>.xml" in those directories (file-stem match)
// Returns nullopt if not found.
std::optional<PresetData> resolvePreset(
    const std::string& nameOrPath,
    const audioplugins::common::analysis::SpellboundDirs& dirs =
        audioplugins::common::analysis::currentDirs());

// Enumerate all available presets of the library, deduplicated, sorted by name.
std::vector<PresetData> enumeratePresets(
    const audioplugins::common::analysis::SpellboundDirs& dirs =
        audioplugins::common::analysis::currentDirs());

} // namespace mt
