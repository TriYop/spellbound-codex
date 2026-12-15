#include "preset_builder/adapters/sqlite_track_repository.hpp"

#include "track_row.hpp"

#include <charconv>
#include <sqlite3.h>
#include <sstream>
#include <stdexcept>

namespace pb {

using namespace detail;

// ── helpers ───────────────────────────────────────────────────────────────────

static std::string floatArrayToJson(const std::array<float, 7>& a) {
    std::ostringstream oss;
    oss << "[";
    for (int i = 0; i < 7; ++i) {
        if (i > 0) oss << ",";
        oss << a[static_cast<size_t>(i)];
    }
    oss << "]";
    return oss.str();
}

// 7 values separated by ';', an empty slot meaning "absent".
static std::string optArrayToText(const std::array<std::optional<float>, 7>& a) {
    std::string out;
    for (size_t i = 0; i < a.size(); ++i) {
        if (i > 0) out += ';';
        if (a[i]) {
            char buf[32];
            // Shortest representation that round-trips exactly; locale-independent.
            const auto r = std::to_chars(buf, buf + sizeof buf, *a[i]);
            out.append(buf, r.ptr);
        }
    }
    return out;
}

static const char* codecStr(Codec c) {
    if (c == Codec::Lossy)    return "lossy";
    if (c == Codec::Lossless) return "lossless";
    return "unknown";
}

static void bindOptFloat(sqlite3_stmt* st, int idx, const std::optional<float>& v) {
    if (v) sqlite3_bind_double(st, idx, static_cast<double>(*v));
    else   sqlite3_bind_null(st, idx);
}

static std::string optStr(const std::optional<std::string>& o) {
    return o ? *o : "";
}

static std::string sourceStr(MetadataSource s) {
    if (s == MetadataSource::acoustid)     return "acoustid";
    if (s == MetadataSource::embedded_tags) return "embedded_tags";
    return "filename";
}

// ── SqliteTrackRepository ────────────────────────────────────────────────────

SqliteTrackRepository::SqliteTrackRepository(Database& db) : db_(db) {}

void SqliteTrackRepository::save(const Track& t) {
    sqlite3* db = db_.handle();
    sqlite3_stmt* st = nullptr;

    sqlite3_prepare_v2(db,
        "INSERT OR REPLACE INTO tracks"
        "(id, path, file_size, added_at, codec, duration_s, needs_reanalysis)"
        " VALUES(?,?,?,?,?,?,?);",
        -1, &st, nullptr);
    sqlite3_bind_text(st, 1, t.id.hash.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, t.path.c_str(),     -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 3, t.fileSize);
    sqlite3_bind_text(st, 4, t.addedAt.c_str(),  -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 5, codecStr(t.codec),  -1, SQLITE_STATIC);
    sqlite3_bind_double(st, 6, t.durationSec);
    sqlite3_bind_int(st, 7, t.needsReanalysis ? 1 : 0);
    sqlite3_step(st);
    sqlite3_finalize(st);

    sqlite3_prepare_v2(db,
        "INSERT OR REPLACE INTO track_metadata"
        "(track_id,title,artist,album,genre,year,source) VALUES(?,?,?,?,?,?,?);",
        -1, &st, nullptr);
    sqlite3_bind_text(st, 1, t.id.hash.c_str(),                -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, optStr(t.metadata.title).c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, optStr(t.metadata.artist).c_str(),-1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 4, optStr(t.metadata.album).c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 5, optStr(t.metadata.genre).c_str(), -1, SQLITE_TRANSIENT);
    if (t.metadata.year)
        sqlite3_bind_int(st, 6, *t.metadata.year);
    else
        sqlite3_bind_null(st, 6);
    sqlite3_bind_text(st, 7, sourceStr(t.metadata.source).c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_step(st);
    sqlite3_finalize(st);

    const auto rmsJson   = floatArrayToJson(t.analysis.bandRmsDb);
    const auto corrJson  = floatArrayToJson(t.analysis.bandCorr);
    const auto transJson = floatArrayToJson(t.analysis.bandTransientDb);
    sqlite3_prepare_v2(db,
        "INSERT OR REPLACE INTO track_analysis"
        "(track_id,band_rms_db,band_corr,band_transient_db,overall_rms_db,overall_corr,lra,"
        " integrated_lufs,plr_db,true_peak_db,band_width_db)"
        " VALUES(?,?,?,?,?,?,?,?,?,?,?);",
        -1, &st, nullptr);
    sqlite3_bind_text(st, 1, t.id.hash.c_str(),  -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, rmsJson.c_str(),     -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, corrJson.c_str(),    -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 4, transJson.c_str(),   -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(st, 5, static_cast<double>(t.analysis.overallRmsDb));
    sqlite3_bind_double(st, 6, static_cast<double>(t.analysis.overallCorr));
    sqlite3_bind_double(st, 7, static_cast<double>(t.analysis.lra));
    bindOptFloat(st, 8,  t.analysis.integratedLufs);
    bindOptFloat(st, 9,  t.analysis.plrDb);
    bindOptFloat(st, 10, t.analysis.truePeakDbtp);
    const auto widthText = optArrayToText(t.analysis.bandWidthDb);
    sqlite3_bind_text(st, 11, widthText.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_step(st);
    sqlite3_finalize(st);
}

std::optional<Track> SqliteTrackRepository::find(const TrackId& id) const {
    sqlite3_stmt* st = nullptr;
    std::string sql = std::string(kSelectJoin) + " WHERE t.id = ?;";
    sqlite3_prepare_v2(db_.handle(), sql.c_str(), -1, &st, nullptr);
    sqlite3_bind_text(st, 1, id.hash.c_str(), -1, SQLITE_TRANSIENT);
    std::optional<Track> result;
    if (sqlite3_step(st) == SQLITE_ROW) result = stmtToTrack(st);
    sqlite3_finalize(st);
    return result;
}

std::optional<Track> SqliteTrackRepository::findByPath(const std::string& path) const {
    sqlite3_stmt* st = nullptr;
    std::string sql = std::string(kSelectJoin) + " WHERE t.path = ?;";
    sqlite3_prepare_v2(db_.handle(), sql.c_str(), -1, &st, nullptr);
    sqlite3_bind_text(st, 1, path.c_str(), -1, SQLITE_TRANSIENT);
    std::optional<Track> result;
    if (sqlite3_step(st) == SQLITE_ROW) result = stmtToTrack(st);
    sqlite3_finalize(st);
    return result;
}

std::vector<Track> SqliteTrackRepository::search(const TrackFilter& filter) const {
    std::string sql = std::string(kSelectJoin);
    std::vector<std::string> clauses;
    if (filter.title)  clauses.push_back("LOWER(m.title)  LIKE '%' || LOWER(?) || '%'");
    if (filter.artist) clauses.push_back("LOWER(m.artist) LIKE '%' || LOWER(?) || '%'");
    if (filter.genre)  clauses.push_back("LOWER(m.genre)  LIKE '%' || LOWER(?) || '%'");

    if (!clauses.empty()) {
        sql += " WHERE ";
        for (size_t i = 0; i < clauses.size(); ++i) {
            if (i > 0) sql += " AND ";
            sql += clauses[i];
        }
    }
    sql += ";";

    sqlite3_stmt* st = nullptr;
    sqlite3_prepare_v2(db_.handle(), sql.c_str(), -1, &st, nullptr);

    int bindIdx = 1;
    if (filter.title)  sqlite3_bind_text(st, bindIdx++, filter.title->c_str(),  -1, SQLITE_TRANSIENT);
    if (filter.artist) sqlite3_bind_text(st, bindIdx++, filter.artist->c_str(), -1, SQLITE_TRANSIENT);
    if (filter.genre)  sqlite3_bind_text(st, bindIdx++, filter.genre->c_str(),  -1, SQLITE_TRANSIENT);

    std::vector<Track> results;
    while (sqlite3_step(st) == SQLITE_ROW) results.push_back(stmtToTrack(st));
    sqlite3_finalize(st);
    return results;
}

std::vector<Track> SqliteTrackRepository::findByMetadata(const std::string& title,
                                                          const std::string& artist) const {
    if (title.empty() || artist.empty()) return {};
    const std::string sql = std::string(kSelectJoin) +
        " WHERE LOWER(m.title) = LOWER(?) AND LOWER(m.artist) = LOWER(?)"
        " ORDER BY t.added_at, t.id;";
    sqlite3_stmt* st = nullptr;
    sqlite3_prepare_v2(db_.handle(), sql.c_str(), -1, &st, nullptr);
    sqlite3_bind_text(st, 1, title.c_str(),  -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, artist.c_str(), -1, SQLITE_TRANSIENT);
    std::vector<Track> results;
    while (sqlite3_step(st) == SQLITE_ROW) results.push_back(stmtToTrack(st));
    sqlite3_finalize(st);
    return results;
}

bool SqliteTrackRepository::existsByBasenameAndSize(const std::string& basename,
                                                      int64_t            size) const {
    sqlite3_stmt* st = nullptr;
    sqlite3_prepare_v2(db_.handle(),
        "SELECT 1 FROM tracks"
        " WHERE file_size = ? AND path LIKE '%' || ? LIMIT 1;",
        -1, &st, nullptr);
    sqlite3_bind_int64(st, 1, size);
    // Match any path whose last component equals basename.
    // We use '/' || basename as suffix; on Windows paths use '\' — acceptable
    // since MasterTweak targets Linux.
    const std::string suffix = "/" + basename;
    sqlite3_bind_text(st, 2, suffix.c_str(), -1, SQLITE_TRANSIENT);
    const bool found = (sqlite3_step(st) == SQLITE_ROW);
    sqlite3_finalize(st);
    return found;
}

std::vector<Track> SqliteTrackRepository::listNeedingReanalysis() const {
    const std::string sql = std::string(kSelectJoin) +
        " WHERE t.needs_reanalysis = 1 ORDER BY t.added_at, t.id;";
    sqlite3_stmt* st = nullptr;
    sqlite3_prepare_v2(db_.handle(), sql.c_str(), -1, &st, nullptr);
    std::vector<Track> results;
    while (sqlite3_step(st) == SQLITE_ROW) results.push_back(stmtToTrack(st));
    sqlite3_finalize(st);
    return results;
}

void SqliteTrackRepository::updateAnalysis(const TrackId& id, const TrackAnalysis& a,
                                           double durationSec, Codec codec) {
    sqlite3* db = db_.handle();
    auto run = [&](const char* sql) {
        if (sqlite3_exec(db, sql, nullptr, nullptr, nullptr) != SQLITE_OK)
            throw std::runtime_error(std::string("updateAnalysis: ") + sqlite3_errmsg(db));
    };
    // SAVEPOINT nests safely if the caller already holds a transaction.
    run("SAVEPOINT pb_update_analysis;");
    try {
        sqlite3_stmt* st = nullptr;
        // A real UPDATE: INSERT OR REPLACE would cascade-delete preset_tracks.
        sqlite3_prepare_v2(db,
            "UPDATE tracks SET duration_s = ?, needs_reanalysis = 0,"
            " codec = CASE WHEN ? = 'unknown' THEN codec ELSE ? END WHERE id = ?;",
            -1, &st, nullptr);
        sqlite3_bind_double(st, 1, durationSec);
        sqlite3_bind_text(st, 2, codecStr(codec), -1, SQLITE_STATIC);
        sqlite3_bind_text(st, 3, codecStr(codec), -1, SQLITE_STATIC);
        sqlite3_bind_text(st, 4, id.hash.c_str(), -1, SQLITE_TRANSIENT);
        const int rc1 = sqlite3_step(st);
        sqlite3_finalize(st);
        if (rc1 != SQLITE_DONE) throw std::runtime_error("updateAnalysis: tracks update failed");
        if (sqlite3_changes(db) == 0) throw std::runtime_error("updateAnalysis: unknown track");

        const auto rmsJson   = floatArrayToJson(a.bandRmsDb);
        const auto corrJson  = floatArrayToJson(a.bandCorr);
        const auto transJson = floatArrayToJson(a.bandTransientDb);
        const auto widthText = optArrayToText(a.bandWidthDb);
        sqlite3_prepare_v2(db,
            "INSERT OR REPLACE INTO track_analysis"
            "(track_id,band_rms_db,band_corr,band_transient_db,overall_rms_db,overall_corr,lra,"
            " integrated_lufs,plr_db,true_peak_db,band_width_db)"
            " VALUES(?,?,?,?,?,?,?,?,?,?,?);",
            -1, &st, nullptr);
        sqlite3_bind_text(st, 1, id.hash.c_str(),  -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, rmsJson.c_str(),   -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 3, corrJson.c_str(),  -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 4, transJson.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_double(st, 5, static_cast<double>(a.overallRmsDb));
        sqlite3_bind_double(st, 6, static_cast<double>(a.overallCorr));
        sqlite3_bind_double(st, 7, static_cast<double>(a.lra));
        bindOptFloat(st, 8,  a.integratedLufs);
        bindOptFloat(st, 9,  a.plrDb);
        bindOptFloat(st, 10, a.truePeakDbtp);
        sqlite3_bind_text(st, 11, widthText.c_str(), -1, SQLITE_TRANSIENT);
        const int rc2 = sqlite3_step(st);
        sqlite3_finalize(st);
        if (rc2 != SQLITE_DONE) throw std::runtime_error("updateAnalysis: analysis upsert failed");
        run("RELEASE pb_update_analysis;");
    } catch (...) {
        sqlite3_exec(db, "ROLLBACK TO pb_update_analysis; RELEASE pb_update_analysis;",
                     nullptr, nullptr, nullptr);
        throw;
    }
}

void SqliteTrackRepository::remove(const TrackId& id) {
    sqlite3_stmt* st = nullptr;
    sqlite3_prepare_v2(db_.handle(),
        "DELETE FROM tracks WHERE id = ?;", -1, &st, nullptr);
    sqlite3_bind_text(st, 1, id.hash.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_step(st);
    sqlite3_finalize(st);
}

} // namespace pb
