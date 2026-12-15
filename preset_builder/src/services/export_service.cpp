#include "preset_builder/services/export_service.hpp"

#include "preset_builder/services/stats_service.hpp"

#include "audioplugins/common/analysis/PresetIO.h"

#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace pb {

namespace {

static constexpr std::array<const char*, 7> kBandAttr = {
    "sub", "lows", "lomid", "mids", "himid", "highs", "air"
};

std::string xmlEscape(const std::string& s) {
    std::string r;
    r.reserve(s.size());
    for (const char c : s) {
        switch (c) {
            case '&':  r += "&amp;";  break;
            case '"':  r += "&quot;"; break;
            case '<':  r += "&lt;";   break;
            case '>':  r += "&gt;";   break;
            default:   r += c;        break;
        }
    }
    return r;
}

std::string formatBandElem(const char* elemName, const std::array<float, 7>& v) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(4);
    oss << "  <" << elemName;
    for (int i = 0; i < 7; ++i)
        oss << ' ' << kBandAttr[static_cast<size_t>(i)]
            << "=\"" << v[static_cast<size_t>(i)] << '"';
    oss << "/>\n";
    return oss.str();
}

} // namespace

void ExportService::exportXml(const Preset& preset,
                              const PresetStats& stats,
                              const std::string& outputPath) const {
    std::ofstream out(outputPath);
    if (!out) throw std::runtime_error("ExportService: cannot write to " + outputPath);

    out << std::fixed << std::setprecision(4);
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    out << "<MixAdvicePreset"
        << " name=\""        << xmlEscape(preset.name)        << "\""
        << " description=\"" << xmlEscape(preset.description) << "\""
        << ">\n";
    out << formatBandElem("BandRmsDb",       stats.bandRmsDb);
    out << formatBandElem("BandMinCorr",     stats.bandCorrMin);
    out << formatBandElem("BandTransientDb", stats.bandTransientDb);
    out << "  <Overall rmsDb=\""  << stats.overallRmsDb
        << "\" minCorr=\"" << stats.overallCorrMin << "\"/>\n";
    out << "</MixAdvicePreset>\n";
}

std::uint64_t ExportService::fnv1a64(const std::string& s) {
    std::uint64_t h = 14695981039346656037ULL;  // 0xcbf29ce484222325
    for (const unsigned char c : s) { h ^= c; h *= 1099511628211ULL; }
    return h;
}

namespace {

std::string hashSuffix(const std::string& original) {
    const std::uint64_t h = ExportService::fnv1a64(original);
    char buf[16];
    std::snprintf(buf, sizeof buf, "-%08x", static_cast<unsigned>(h & 0xffffffffu));
    return buf;
}

bool isWindowsReserved(const std::string& stem) {
    std::string base = stem.substr(0, stem.find('.'));
    for (char& c : base) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (base == "CON" || base == "PRN" || base == "AUX" || base == "NUL") return true;
    return base.size() == 4 && (base.rfind("COM", 0) == 0 || base.rfind("LPT", 0) == 0) &&
           base[3] >= '1' && base[3] <= '9';
}

} // namespace

std::string ExportService::sanitiseFileName(const std::string& name) {
    constexpr size_t kMaxStem = 100;
    std::string r;
    r.reserve(name.size());
    bool changed = false;
    for (const char c : name) {
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                        (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (!ok) changed = true;
        r += ok ? c : '_';
    }
    if (r.size() > kMaxStem) { r.resize(kMaxStem); changed = true; }
    while (!r.empty() && r.back() == '.') { r.pop_back(); changed = true; }  // Windows
    if (r.empty() || r == "." || r == "..") { r = "preset"; changed = true; }
    if (r.front() == '.' || isWindowsReserved(r)) { r.insert(r.begin(), '_'); changed = true; }
    if (changed) r += hashSuffix(name);
    return r;
}

namespace {

// Mean of the values present; nullopt if none.
class OptionalMean {
public:
    void add(const std::optional<float>& v) {
        if (v && std::isfinite(*v)) { sum_ += *v; ++n_; }
    }
    std::optional<float> mean() const {
        if (n_ == 0) return std::nullopt;
        return static_cast<float>(sum_ / n_);
    }
private:
    double sum_ = 0;
    int    n_   = 0;
};

} // namespace

namespace {

audioplugins::common::analysis::PresetData aggregate(const Preset& preset,
                                                     const std::vector<Track>& tracks) {
    namespace an = audioplugins::common::analysis;
    const PresetStats stats = StatsService{}.compute(tracks);

    an::PresetData out;
    out.name            = preset.name;
    out.description     = preset.description;
    out.bandRmsDb       = stats.bandRmsDb;
    out.bandMinCorr     = stats.bandCorrMin;
    out.bandTransientDb = stats.bandTransientDb;
    out.overallRmsDb    = stats.overallRmsDb;
    out.overallMinCorr  = stats.overallCorrMin;

    OptionalMean lufs, plr, lra, tp;
    std::array<OptionalMean, 7> width;
    for (const auto& t : tracks) {
        lufs.add(t.analysis.integratedLufs);
        plr.add(t.analysis.plrDb);
        tp.add(t.analysis.truePeakDbtp);
        if (t.analysis.lra > 0.f) lra.add(t.analysis.lra);  // 0 = absent
        for (size_t i = 0; i < 7; ++i) width[i].add(t.analysis.bandWidthDb[i]);
    }
    out.integratedLufs = lufs.mean();
    out.plrDb          = plr.mean();
    out.lraLu          = lra.mean();
    out.truePeakDbtp   = tp.mean();
    for (size_t i = 0; i < 7; ++i) out.bandWidthDb[i] = width[i].mean();
    return out;
}

} // namespace

std::string ExportService::exportPresetTo(const Preset& preset,
                                          const std::vector<Track>& tracks,
                                          const std::string& filePath) const {
    namespace fs = std::filesystem;
    const auto data = aggregate(preset, tracks);
    const fs::path parent = fs::path(filePath).parent_path();
    if (!parent.empty()) {
        std::error_code ec;
        fs::create_directories(parent, ec);
        if (ec) throw std::runtime_error("ExportService: cannot create " + parent.string() +
                                         ": " + ec.message());
    }
    std::string err;
    if (!audioplugins::common::analysis::PresetIO::save(data, filePath, &err))
        throw std::runtime_error("ExportService: " + err);
    return filePath;
}

std::string ExportService::exportPreset(const Preset& preset,
                                        const std::vector<Track>& tracks,
                                        const std::string& dir) const {
    namespace fs = std::filesystem;
    const std::string stem = sanitiseFileName(preset.name);
    fs::path path = fs::path(dir) / (stem + ".xml");

    // A file that is not this very preset (different preset, corrupt or
    // foreign XML; e.g. a case-only clash on a case-insensitive file system)
    // is never overwritten: use a hashed name; if that is taken by something
    // else too, fail rather than overwrite.
    auto holdsOther = [&](const fs::path& p) {
        std::error_code ec;
        if (!fs::exists(p, ec)) return false;
        const auto existing = audioplugins::common::analysis::PresetIO::load(p.string());
        return !existing || existing->name != preset.name;
    };
    if (holdsOther(path)) {
        path = fs::path(dir) / (stem + hashSuffix(preset.name) + ".xml");
        if (holdsOther(path))
            throw std::runtime_error("ExportService: refusing to overwrite " + path.string() +
                                     " (holds another preset or an unreadable file)");
    }
    return exportPresetTo(preset, tracks, path.string());
}

} // namespace pb
