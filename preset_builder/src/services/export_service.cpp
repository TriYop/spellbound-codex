#include "preset_builder/services/export_service.hpp"

#include "preset_builder/services/stats_service.hpp"

#include "audioplugins/common/analysis/PresetIO.h"

#include <array>
#include <cmath>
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

std::string ExportService::sanitiseFileName(const std::string& name) {
    std::string r;
    r.reserve(name.size());
    for (const char c : name) {
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                        (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        r += ok ? c : '_';
    }
    if (r.empty() || r == "." || r == "..") r = "preset";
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

std::string ExportService::exportPreset(const Preset& preset,
                                        const std::vector<Track>& tracks,
                                        const std::string& dir) const {
    namespace an = audioplugins::common::analysis;
    namespace fs = std::filesystem;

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

    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) throw std::runtime_error("ExportService: cannot create " + dir + ": " + ec.message());

    const std::string path = (fs::path(dir) / (sanitiseFileName(preset.name) + ".xml")).string();
    std::string err;
    if (!an::PresetIO::save(out, path, &err))
        throw std::runtime_error("ExportService: " + err);
    return path;
}

} // namespace pb
