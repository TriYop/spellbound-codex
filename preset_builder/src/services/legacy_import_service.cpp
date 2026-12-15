#include "preset_builder/services/legacy_import_service.hpp"

#include <sqlite3.h>

#include <algorithm>
#include <cstdlib>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>

namespace pb {

namespace {

struct DbCloser { void operator()(sqlite3* d) const { sqlite3_close(d); } };
struct StmtFinalizer { void operator()(sqlite3_stmt* s) const { sqlite3_finalize(s); } };
using DbPtr   = std::unique_ptr<sqlite3, DbCloser>;
using StmtPtr = std::unique_ptr<sqlite3_stmt, StmtFinalizer>;

StmtPtr prepare(sqlite3* db, const char* sql) {
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &st, nullptr) != SQLITE_OK)
        throw std::runtime_error(std::string("legacy database: ") + sqlite3_errmsg(db));
    return StmtPtr(st);
}

std::string text(sqlite3_stmt* st, int i) {
    const auto* v = sqlite3_column_text(st, i);
    return v ? reinterpret_cast<const char*>(v) : "";
}

std::optional<std::string> optText(sqlite3_stmt* st, int i) {
    auto s = text(st, i);
    if (s.empty()) return std::nullopt;
    return s;
}

// Legacy arrays are JSON text such as "[-20.1,-21,...]".
std::array<float, 7> parseArray(const std::string& s) {
    std::array<float, 7> a{};
    if (s.size() < 2) return a;
    std::istringstream iss(s.substr(1, s.size() - 2));
    std::string tok;
    for (size_t i = 0; i < a.size() && std::getline(iss, tok, ','); ++i)
        a[i] = static_cast<float>(std::strtod(tok.c_str(), nullptr));
    return a;
}

MetadataSource parseSource(const std::string& s) {
    if (s == "acoustid") return MetadataSource::acoustid;
    if (s == "embedded_tags") return MetadataSource::embedded_tags;
    return MetadataSource::filename;
}

struct Transaction {
    sqlite3* db;
    bool done = false;
    explicit Transaction(sqlite3* d) : db(d) {
        if (sqlite3_exec(db, "BEGIN;", nullptr, nullptr, nullptr) != SQLITE_OK)
            throw std::runtime_error("cannot begin transaction on target database");
    }
    void commit() {
        if (sqlite3_exec(db, "COMMIT;", nullptr, nullptr, nullptr) != SQLITE_OK)
            throw std::runtime_error("cannot commit import");
        done = true;
    }
    ~Transaction() { if (!done) sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr); }
};

} // namespace

std::string LegacyImportService::defaultLegacyPath() {
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg)
        return std::string(xdg) + "/MixAdvice/preset_builder.db";
    const char* home = std::getenv("HOME");
    return std::string(home ? home : "") + "/.config/MixAdvice/preset_builder.db";
}

ImportReport LegacyImportService::import(const std::string& legacyDbPath,
                                         TrackRepository& tracks, PresetRepository& presets,
                                         std::function<void(int)> progress) const {
    ImportReport report;
    try {
        sqlite3* raw = nullptr;
        const int rc = sqlite3_open_v2(legacyDbPath.c_str(), &raw, SQLITE_OPEN_READONLY, nullptr);
        DbPtr src(raw);
        // The source is a WAL-mode database. A SQLITE_OPEN_READONLY connection
        // never writes the main file (it only reads -wal/-shm when present),
        // so the legacy database is left byte-identical.
        if (rc != SQLITE_OK)
            throw std::runtime_error("cannot open legacy database '" + legacyDbPath + "'");

        Transaction tx(target_.handle());

        // Legacy row id -> hash, for the tracks that are usable.
        std::map<sqlite3_int64, std::string> hashById;
        int scanned = 0;
        {
            auto st = prepare(src.get(),
                "SELECT t.id, t.file_path, t.file_hash, t.duration_s, t.added_at,"
                "       m.title, m.artist, m.album, m.genre, m.year, m.source,"
                "       a.band_rms_db, a.band_correlation, a.band_transient_db,"
                "       a.overall_rms_db, a.overall_correlation"
                "  FROM tracks t"
                "  LEFT JOIN track_metadata m ON m.track_id = t.id"
                "  LEFT JOIN track_analysis a ON a.track_id = t.id"
                "  ORDER BY t.id;");
            int rc2;
            while ((rc2 = sqlite3_step(st.get())) == SQLITE_ROW) {
                auto* s = st.get();
                const std::string hash = text(s, 2);
                if (hash.empty()) { ++report.skippedNoHash; continue; }
                const auto id = sqlite3_column_int64(s, 0);
                hashById[id] = hash;

                if (tracks.find({hash})) {
                    ++report.skippedDuplicates;
                } else {
                    Track t;
                    t.id.hash   = hash;
                    t.path      = text(s, 1);
                    t.durationSec = sqlite3_column_double(s, 3);
                    t.addedAt   = text(s, 4);
                    // No file_size in the legacy schema: fileSize stays 0.
                    t.codec     = codecFromPath(t.path);
                    t.needsReanalysis = true;
                    t.metadata.title  = optText(s, 5);
                    t.metadata.artist = optText(s, 6);
                    t.metadata.album  = optText(s, 7);
                    t.metadata.genre  = optText(s, 8);
                    if (sqlite3_column_type(s, 9) != SQLITE_NULL)
                        t.metadata.year = sqlite3_column_int(s, 9);
                    t.metadata.source = parseSource(text(s, 10));
                    if (sqlite3_column_type(s, 11) != SQLITE_NULL) {
                        t.analysis.bandRmsDb       = parseArray(text(s, 11));
                        t.analysis.bandCorr        = parseArray(text(s, 12));
                        t.analysis.bandTransientDb = parseArray(text(s, 13));
                        t.analysis.overallRmsDb    = static_cast<float>(sqlite3_column_double(s, 14));
                        t.analysis.overallCorr     = static_cast<float>(sqlite3_column_double(s, 15));
                    }
                    tracks.save(t);
                    ++report.tracks;
                }
                if (progress && ++scanned % 100 == 0) progress(scanned);
            }
            if (rc2 != SQLITE_DONE)
                throw std::runtime_error(std::string("legacy database: ") + sqlite3_errmsg(src.get()));
        }

        // Presets and links, after all tracks are saved (track save replaces rows).
        {
            auto ps = prepare(src.get(),
                "SELECT id, name, COALESCE(description,''), COALESCE(created_at,'') FROM presets ORDER BY id;");
            auto ls = prepare(src.get(),
                "SELECT track_id FROM preset_tracks WHERE preset_id = ? ORDER BY track_id;");
            const auto existing = presets.listAll();
            while (sqlite3_step(ps.get()) == SQLITE_ROW) {
                Preset p;
                const auto pid = sqlite3_column_int64(ps.get(), 0);
                p.id.uuid     = "legacy-" + std::to_string(pid);
                p.name        = text(ps.get(), 1);
                p.description = text(ps.get(), 2);
                p.createdAt   = text(ps.get(), 3);
                const Preset* known = nullptr;
                for (const auto& e : existing) {
                    if (e.id.uuid == p.id.uuid) known = &e;
                    else if (e.name == p.name)
                        throw std::runtime_error("preset name already exists in the target database: '" + p.name + "'");
                }
                sqlite3_reset(ls.get());
                sqlite3_bind_int64(ls.get(), 1, pid);
                while (sqlite3_step(ls.get()) == SQLITE_ROW) {
                    const auto it = hashById.find(sqlite3_column_int64(ls.get(), 0));
                    if (it == hashById.end()) continue;
                    p.trackIds.push_back({it->second});
                    const bool had = known && std::find(known->trackIds.begin(), known->trackIds.end(),
                                                        TrackId{it->second}) != known->trackIds.end();
                    if (!had) ++report.links;
                }
                presets.save(p);
                if (!known) ++report.presets;
            }
        }
        tx.commit();
    } catch (const std::exception& e) {
        report = ImportReport{};
        report.error = e.what();
    }
    return report;
}

} // namespace pb
