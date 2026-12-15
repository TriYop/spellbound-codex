#include "mastertweak/preset.hpp"

#include "audioplugins/common/analysis/PresetIO.h"

#include <algorithm>
#include <cctype>
#include <filesystem>

namespace mt {

namespace fs = std::filesystem;

namespace {

PresetData toMtPresetData(const audioplugins::common::analysis::PresetData& src) {
    PresetData out;
    out.name            = src.name;
    out.description      = src.description;
    out.bandRmsDb        = src.bandRmsDb;
    out.bandMinCorr      = src.bandMinCorr;
    out.bandTransientDb  = src.bandTransientDb;
    out.overallRmsDb     = src.overallRmsDb;
    out.overallMinCorr   = src.overallMinCorr;
    return out;
}

} // anonymous namespace

std::optional<PresetData> loadPreset(const std::string& xmlPath, std::string* errOut) {
    auto p = audioplugins::common::analysis::PresetIO::load(xmlPath, errOut);
    if (!p) return std::nullopt;
    return toMtPresetData(*p);
}

std::vector<PresetData> loadPresetsFromDir(const std::string& dirPath) {
    const auto common = audioplugins::common::analysis::PresetIO::loadFromDirectory(dirPath);
    std::vector<PresetData> out;
    out.reserve(common.size());
    for (const auto& p : common) out.push_back(toMtPresetData(p));
    return out;
}

std::optional<PresetData> resolvePreset(const std::string& nameOrPath,
                                         const audioplugins::common::analysis::SpellboundDirs& dirs) {
    // 1. Literal path
    if (nameOrPath.find('/') != std::string::npos || nameOrPath.ends_with(".xml")) {
        return loadPreset(nameOrPath);
    }

    // 2. Library lookup by preset name (user dir overrides system, see Common).
    for (const auto& p : audioplugins::common::analysis::loadPresetLibrary(dirs)) {
        if (p.name == nameOrPath) return toMtPresetData(p);
    }

    // 3. File-stem match, highest priority directory first.
    for (const auto& dir : {dirs.userPresets(), dirs.systemPresets(), dirs.legacyPresets}) {
        if (dir.empty()) continue;
        const fs::path xmlPath = dir / (nameOrPath + ".xml");
        std::error_code ec;
        if (fs::exists(xmlPath, ec)) {
            if (auto p = loadPreset(xmlPath.string())) return p;
        }
    }
    return std::nullopt;
}

std::vector<PresetData> enumeratePresets(
    const audioplugins::common::analysis::SpellboundDirs& dirs) {
    std::vector<PresetData> result;
    for (const auto& p : audioplugins::common::analysis::loadPresetLibrary(dirs))
        result.push_back(toMtPresetData(p));

    std::sort(result.begin(), result.end(), [](const PresetData& a, const PresetData& b) {
        auto toLower = [](const std::string& s) {
            std::string t = s;
            for (char& c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return t;
        };
        return toLower(a.name) < toLower(b.name);
    });

    return result;
}

} // namespace mt
