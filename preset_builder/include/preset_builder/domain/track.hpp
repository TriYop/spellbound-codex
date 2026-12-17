#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <algorithm>
#include <cctype>
#include <string>

namespace pb {

struct TrackId {
    std::string hash;  // SHA-256 hex (64 chars)
    bool operator==(const TrackId&) const = default;
};

enum class MetadataSource { acoustid, embedded_tags, filename };

struct TrackMetadata {
    std::optional<std::string> title;
    std::optional<std::string> artist;
    std::optional<std::string> album;
    std::optional<std::string> genre;
    std::optional<int>         year;
    MetadataSource             source = MetadataSource::filename;
};

struct TrackAnalysis {
    std::array<float, 7> bandRmsDb{};       // per-band long-term RMS (dBFS)
    std::array<float, 7> bandCorr{};        // per-band L/R Pearson correlation
    std::array<float, 7> bandTransientDb{}; // per-band crest factor (dB)
    float                overallRmsDb = 0.f;
    float                overallCorr  = 1.f;
    float                lra          = 0.f;
    // Absent (nullopt) when the signal is below the silence floors.
    std::optional<float> integratedLufs;
    std::optional<float> plrDb;
    std::optional<float> truePeakDbtp;
    std::array<std::optional<float>, 7> bandWidthDb{};  // side/mid ratio per band
};

enum class Codec { Unknown, Lossy, Lossless };

// Classifies a file by extension: flac/wav/aiff/aif = Lossless, any other
// extension = Lossy, no extension (or empty path) = Unknown.
inline Codec codecFromPath(const std::string& path) {
    const auto slash = path.find_last_of("/\\");
    const auto base  = slash == std::string::npos ? path : path.substr(slash + 1);
    const auto dot   = base.find_last_of('.');
    if (dot == std::string::npos || dot + 1 >= base.size()) return Codec::Unknown;
    std::string ext = base.substr(dot + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (ext == "flac" || ext == "wav" || ext == "aiff" || ext == "aif")
        return Codec::Lossless;
    return Codec::Lossy;
}

// All fields optional; only provided fields become WHERE clauses (AND).
// Empty TrackFilter means "all tracks".
struct TrackFilter {
    std::optional<std::string> title;
    std::optional<std::string> artist;
    std::optional<std::string> genre;
};

struct Track {
    TrackId       id;
    std::string   path;
    int64_t       fileSize  = 0;  // bytes, from stat at ingest time
    TrackMetadata metadata;
    TrackAnalysis analysis;
    std::string   addedAt;  // ISO 8601 (UTC)
    Codec         codec = Codec::Unknown;
    double        durationSec     = 0;
    bool          needsReanalysis = false;
};

} // namespace pb
