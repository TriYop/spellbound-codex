#pragma once
// Internal (not installed): shared SELECT + row mapping for tracks, used by
// the SQLite track and preset repositories.

#include "preset_builder/domain/track.hpp"

#include <charconv>
#include <sqlite3.h>
#include <sstream>
#include <string>

namespace pb::detail {

inline std::array<float, 7> jsonToFloatArray(const std::string& s) {
    std::array<float, 7> a{};
    if (s.size() < 2) return a;
    std::string inner = s.substr(1, s.size() - 2);
    std::istringstream iss(inner);
    std::string tok;
    int i = 0;
    while (std::getline(iss, tok, ',') && i < 7)
        a[static_cast<size_t>(i++)] = std::stof(tok);
    return a;
}

inline std::array<std::optional<float>, 7> textToOptArray(const std::string& s) {
    std::array<std::optional<float>, 7> a{};
    size_t pos = 0;
    for (size_t i = 0; i < a.size() && pos <= s.size(); ++i) {
        size_t end = s.find(';', pos);
        if (end == std::string::npos) end = s.size();
        if (end > pos) {
            float v = 0.f;
            const auto r = std::from_chars(s.data() + pos, s.data() + end, v);
            if (r.ec == std::errc()) a[i] = v;
        }
        pos = end + 1;
    }
    return a;
}

inline Codec codecFrom(const std::string& s) {
    if (s == "lossy")    return Codec::Lossy;
    if (s == "lossless") return Codec::Lossless;
    return Codec::Unknown;
}

inline std::optional<float> optFloatCol(sqlite3_stmt* st, int idx) {
    if (sqlite3_column_type(st, idx) == SQLITE_NULL) return std::nullopt;
    return static_cast<float>(sqlite3_column_double(st, idx));
}

inline MetadataSource sourceFrom(const std::string& s) {
    if (s == "acoustid")      return MetadataSource::acoustid;
    if (s == "embedded_tags") return MetadataSource::embedded_tags;
    return MetadataSource::filename;
}

// ── row builder ───────────────────────────────────────────────────────────────

inline const char* const kSelectJoin =
    "SELECT t.id, t.path, t.file_size, t.added_at,"
    "       m.title, m.artist, m.album, m.genre, m.year, m.source,"
    "       a.band_rms_db, a.band_corr, a.band_transient_db,"
    "       a.overall_rms_db, a.overall_corr, a.lra,"
    "       t.codec, t.duration_s, t.needs_reanalysis,"
    "       a.integrated_lufs, a.plr_db, a.true_peak_db, a.band_width_db"
    "  FROM tracks t"
    "  LEFT JOIN track_metadata m ON m.track_id = t.id"
    "  LEFT JOIN track_analysis a ON a.track_id = t.id";

inline Track stmtToTrack(sqlite3_stmt* st) {
    Track t;
    t.id.hash  = reinterpret_cast<const char*>(sqlite3_column_text(st, 0));
    t.path     = reinterpret_cast<const char*>(sqlite3_column_text(st, 1));
    t.fileSize = sqlite3_column_int64(st, 2);
    t.addedAt  = reinterpret_cast<const char*>(sqlite3_column_text(st, 3));

    auto optCol = [&](int i) -> std::optional<std::string> {
        const unsigned char* v = sqlite3_column_text(st, i);
        if (!v || *v == '\0') return std::nullopt;
        return std::string(reinterpret_cast<const char*>(v));
    };
    auto col = [&](int i) -> std::string {
        const unsigned char* v = sqlite3_column_text(st, i);
        return v ? reinterpret_cast<const char*>(v) : "";
    };

    t.metadata.title  = optCol(4);
    t.metadata.artist = optCol(5);
    t.metadata.album  = optCol(6);
    t.metadata.genre  = optCol(7);
    if (sqlite3_column_type(st, 8) != SQLITE_NULL)
        t.metadata.year = sqlite3_column_int(st, 8);
    t.metadata.source = sourceFrom(col(9));

    t.analysis.bandRmsDb       = jsonToFloatArray(col(10));
    t.analysis.bandCorr        = jsonToFloatArray(col(11));
    t.analysis.bandTransientDb = jsonToFloatArray(col(12));
    t.analysis.overallRmsDb    = static_cast<float>(sqlite3_column_double(st, 13));
    t.analysis.overallCorr     = static_cast<float>(sqlite3_column_double(st, 14));
    t.analysis.lra             = static_cast<float>(sqlite3_column_double(st, 15));
    t.codec           = codecFrom(col(16));
    t.durationSec     = sqlite3_column_double(st, 17);
    t.needsReanalysis = sqlite3_column_int(st, 18) != 0;
    t.analysis.integratedLufs = optFloatCol(st, 19);
    t.analysis.plrDb          = optFloatCol(st, 20);
    t.analysis.truePeakDbtp   = optFloatCol(st, 21);
    t.analysis.bandWidthDb    = textToOptArray(col(22));
    return t;
}


} // namespace pb::detail
