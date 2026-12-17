#include "preset_builder/adapters/sqlite_preset_repository.hpp"

#include "track_row.hpp"

#include <sqlite3.h>
#include <sstream>
#include <stdexcept>

namespace pb {

SqlitePresetRepository::SqlitePresetRepository(Database& db) : db_(db) {}

static Preset stmtToPreset(sqlite3_stmt* st) {
    Preset p;
    auto col = [&](int i) -> std::string {
        const unsigned char* v = sqlite3_column_text(st, i);
        return v ? reinterpret_cast<const char*>(v) : "";
    };
    p.id.uuid     = col(0);
    p.name        = col(1);
    p.description = col(2);
    p.createdAt   = col(3);
    return p;
}

static void loadTrackIds(sqlite3* db, Preset& p) {
    sqlite3_stmt* st = nullptr;
    sqlite3_prepare_v2(db,
        "SELECT track_id FROM preset_tracks WHERE preset_id = ?;",
        -1, &st, nullptr);
    sqlite3_bind_text(st, 1, p.id.uuid.c_str(), -1, SQLITE_TRANSIENT);
    while (sqlite3_step(st) == SQLITE_ROW) {
        TrackId tid;
        tid.hash = reinterpret_cast<const char*>(sqlite3_column_text(st, 0));
        p.trackIds.push_back(tid);
    }
    sqlite3_finalize(st);
}

std::optional<Preset> SqlitePresetRepository::find(const PresetId& id) const {
    sqlite3_stmt* st = nullptr;
    sqlite3_prepare_v2(db_.handle(),
        "SELECT id, name, description, created_at FROM presets WHERE id = ?;",
        -1, &st, nullptr);
    sqlite3_bind_text(st, 1, id.uuid.c_str(), -1, SQLITE_TRANSIENT);

    std::optional<Preset> result;
    if (sqlite3_step(st) == SQLITE_ROW) {
        result = stmtToPreset(st);
        loadTrackIds(db_.handle(), *result);
    }
    sqlite3_finalize(st);
    return result;
}

std::vector<Preset> SqlitePresetRepository::listAll() const {
    sqlite3_stmt* st = nullptr;
    sqlite3_prepare_v2(db_.handle(),
        "SELECT id, name, description, created_at FROM presets;",
        -1, &st, nullptr);

    std::vector<Preset> results;
    while (sqlite3_step(st) == SQLITE_ROW) {
        auto p = stmtToPreset(st);
        loadTrackIds(db_.handle(), p);
        results.push_back(std::move(p));
    }
    sqlite3_finalize(st);
    return results;
}

std::vector<Track> SqlitePresetRepository::tracksFor(const PresetId& id) const {
    const std::string sql = std::string(detail::kSelectJoin) +
        " INNER JOIN preset_tracks pt ON pt.track_id = t.id"
        " WHERE pt.preset_id = ?;";
    sqlite3_stmt* st = nullptr;
    sqlite3_prepare_v2(db_.handle(), sql.c_str(), -1, &st, nullptr);
    sqlite3_bind_text(st, 1, id.uuid.c_str(), -1, SQLITE_TRANSIENT);
    std::vector<Track> tracks;
    while (sqlite3_step(st) == SQLITE_ROW) tracks.push_back(detail::stmtToTrack(st));
    sqlite3_finalize(st);
    return tracks;
}

void SqlitePresetRepository::save(const Preset& preset) {
    sqlite3* db = db_.handle();
    auto fail = [&](const char* what) {
        throw std::runtime_error(std::string("preset save: ") + what + ": " + sqlite3_errmsg(db));
    };
    // Runs one statement to completion; throws on any prepare/step failure.
    auto run = [&](const char* sql, const char* what, auto bind) {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db, sql, -1, &st, nullptr) != SQLITE_OK) fail(what);
        bind(st);
        const int rc = sqlite3_step(st);
        sqlite3_finalize(st);
        if (rc != SQLITE_DONE) fail(what);
    };
    if (sqlite3_exec(db, "SAVEPOINT pb_preset_save;", nullptr, nullptr, nullptr) != SQLITE_OK)
        fail("savepoint");
    try {
        run("INSERT INTO presets(id, name, description, created_at) VALUES(?,?,?,?)"
            " ON CONFLICT(id) DO UPDATE SET name = excluded.name,"
            " description = excluded.description, created_at = excluded.created_at;",
            "presets", [&](sqlite3_stmt* st) {
                sqlite3_bind_text(st, 1, preset.id.uuid.c_str(),    -1, SQLITE_TRANSIENT);
                sqlite3_bind_text(st, 2, preset.name.c_str(),        -1, SQLITE_TRANSIENT);
                sqlite3_bind_text(st, 3, preset.description.c_str(), -1, SQLITE_TRANSIENT);
                sqlite3_bind_text(st, 4, preset.createdAt.c_str(),   -1, SQLITE_TRANSIENT);
            });
        // Replace track associations.
        run("DELETE FROM preset_tracks WHERE preset_id = ?;", "clear links",
            [&](sqlite3_stmt* st) {
                sqlite3_bind_text(st, 1, preset.id.uuid.c_str(), -1, SQLITE_TRANSIENT);
            });
        for (const auto& tid : preset.trackIds) {
            run("INSERT OR IGNORE INTO preset_tracks(preset_id, track_id) VALUES(?,?);", "link",
                [&](sqlite3_stmt* st) {
                    sqlite3_bind_text(st, 1, preset.id.uuid.c_str(), -1, SQLITE_TRANSIENT);
                    sqlite3_bind_text(st, 2, tid.hash.c_str(),        -1, SQLITE_TRANSIENT);
                });
        }
        if (sqlite3_exec(db, "RELEASE pb_preset_save;", nullptr, nullptr, nullptr) != SQLITE_OK)
            fail("release");
    } catch (...) {
        sqlite3_exec(db, "ROLLBACK TO pb_preset_save; RELEASE pb_preset_save;",
                     nullptr, nullptr, nullptr);
        throw;
    }
}

void SqlitePresetRepository::remove(const PresetId& id) {
    sqlite3_stmt* st = nullptr;
    sqlite3_prepare_v2(db_.handle(),
        "DELETE FROM presets WHERE id = ?;", -1, &st, nullptr);
    sqlite3_bind_text(st, 1, id.uuid.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_step(st);
    sqlite3_finalize(st);
}

void SqlitePresetRepository::replaceTrackInPresets(const TrackId& from, const TrackId& to) {
    sqlite3* db = db_.handle();
    // SAVEPOINT nests safely if the caller already holds a transaction.
    auto run = [&](const char* sql) {
        char* err = nullptr;
        if (sqlite3_exec(db, sql, nullptr, nullptr, &err) != SQLITE_OK) {
            const std::string msg = err ? err : "sqlite error";
            sqlite3_free(err);
            throw std::runtime_error("replaceTrackInPresets: " + msg);
        }
    };
    auto step = [&](const char* sql) {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db, sql, -1, &st, nullptr) != SQLITE_OK)
            throw std::runtime_error("replaceTrackInPresets: prepare failed");
        sqlite3_bind_text(st, 1, to.hash.c_str(),   -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 2, from.hash.c_str(), -1, SQLITE_TRANSIENT);
        const int rc = sqlite3_step(st);
        sqlite3_finalize(st);
        if (rc != SQLITE_DONE) throw std::runtime_error("replaceTrackInPresets: step failed");
    };

    run("SAVEPOINT pb_replace_track;");
    try {
        step("INSERT OR IGNORE INTO preset_tracks(preset_id, track_id)"
             " SELECT preset_id, ? FROM preset_tracks WHERE track_id = ?;");
        sqlite3_stmt* st = nullptr;
        sqlite3_prepare_v2(db, "DELETE FROM preset_tracks WHERE track_id = ?;", -1, &st, nullptr);
        sqlite3_bind_text(st, 1, from.hash.c_str(), -1, SQLITE_TRANSIENT);
        const int rc = sqlite3_step(st);
        sqlite3_finalize(st);
        if (rc != SQLITE_DONE) throw std::runtime_error("replaceTrackInPresets: delete failed");
        run("RELEASE pb_replace_track;");
    } catch (...) {
        sqlite3_exec(db, "ROLLBACK TO pb_replace_track; RELEASE pb_replace_track;",
                     nullptr, nullptr, nullptr);
        throw;
    }
}

} // namespace pb
