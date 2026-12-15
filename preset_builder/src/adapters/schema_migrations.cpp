#include "preset_builder/adapters/schema_migrations.hpp"

#include "preset_builder/adapters/database.hpp"

#include <sqlite3.h>
#include <stdexcept>
#include <string>

namespace pb {

static void exec(sqlite3* db, const char* sql) {
    char* err = nullptr;
    if (sqlite3_exec(db, sql, nullptr, nullptr, &err) != SQLITE_OK) {
        std::string msg = err ? err : "unknown error";
        sqlite3_free(err);
        throw std::runtime_error("Database: SQL error: " + msg);
    }
}

// v1: the schema as created by the C++ tool before versioning existed.
// Idempotent, so it also upgrades unversioned (user_version 0) C++ databases,
// including those that predate file_size / lra.
static void migrateToV1(sqlite3* db) {
    exec(db, R"(
        CREATE TABLE IF NOT EXISTS tracks (
            id        TEXT PRIMARY KEY,
            path      TEXT,
            file_size INTEGER DEFAULT 0,
            added_at  TEXT
        );
    )");
    sqlite3_exec(db, "ALTER TABLE tracks ADD COLUMN file_size INTEGER DEFAULT 0;",
                 nullptr, nullptr, nullptr);
    exec(db, R"(
        CREATE TABLE IF NOT EXISTS track_metadata (
            track_id TEXT PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,
            title    TEXT,
            artist   TEXT,
            album    TEXT,
            genre    TEXT,
            year     INTEGER,
            source   TEXT
        );
    )");
    exec(db, R"(
        CREATE TABLE IF NOT EXISTS track_analysis (
            track_id           TEXT PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,
            band_rms_db        TEXT,
            band_corr          TEXT,
            band_transient_db  TEXT,
            overall_rms_db     REAL,
            overall_corr       REAL
        );
    )");
    sqlite3_exec(db, "ALTER TABLE track_analysis ADD COLUMN lra REAL DEFAULT 0;",
                 nullptr, nullptr, nullptr);
    exec(db, R"(
        CREATE TABLE IF NOT EXISTS presets (
            id          TEXT PRIMARY KEY,
            name        TEXT,
            description TEXT,
            created_at  TEXT
        );
    )");
    exec(db, R"(
        CREATE TABLE IF NOT EXISTS preset_tracks (
            preset_id TEXT REFERENCES presets(id) ON DELETE CASCADE,
            track_id  TEXT REFERENCES tracks(id)  ON DELETE CASCADE,
            PRIMARY KEY (preset_id, track_id)
        );
    )");
}

static void migrateToV2(sqlite3* db) {
    exec(db, "ALTER TABLE tracks ADD COLUMN codec TEXT DEFAULT 'unknown';");
    exec(db, "ALTER TABLE tracks ADD COLUMN duration_s REAL DEFAULT 0;");
    exec(db, "ALTER TABLE tracks ADD COLUMN needs_reanalysis INTEGER DEFAULT 0;");
    exec(db, "ALTER TABLE track_analysis ADD COLUMN integrated_lufs REAL;");
    exec(db, "ALTER TABLE track_analysis ADD COLUMN plr_db REAL;");
    exec(db, "ALTER TABLE track_analysis ADD COLUMN true_peak_db REAL;");
    exec(db, "ALTER TABLE track_analysis ADD COLUMN band_width_db TEXT DEFAULT '';");
    // Rows ingested before v2 lack the new measurements: flag them.
    exec(db, "UPDATE tracks SET needs_reanalysis = 1;");
}

const std::vector<Migration>& builtinMigrations() {
    static const std::vector<Migration> m = {
        {1, migrateToV1},
        {2, migrateToV2},
    };
    return m;
}

int latestSchemaVersion() { return builtinMigrations().back().version; }

void migrate(Database& db) { migrate(db, builtinMigrations()); }

void migrate(Database& db, const std::vector<Migration>& migrations) {
    sqlite3* h = db.handle();
    for (const auto& m : migrations) {
        if (m.version <= db.schemaVersion()) continue;
        exec(h, "BEGIN;");
        try {
            m.apply(h);
            exec(h, ("PRAGMA user_version = " + std::to_string(m.version) + ";").c_str());
            exec(h, "COMMIT;");
        } catch (...) {
            sqlite3_exec(h, "ROLLBACK;", nullptr, nullptr, nullptr);
            throw;
        }
    }
}

} // namespace pb
