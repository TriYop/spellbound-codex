#include "preset_builder/adapters/database.hpp"

#include "preset_builder/adapters/schema_migrations.hpp"

#include <audioplugins/common/analysis/SpellboundPaths.h>
#include <sqlite3.h>
#include <stdexcept>
#include <string>

namespace pb {

using audioplugins::common::analysis::SpellboundDirs;

static void exec(sqlite3* db, const char* sql) {
    char* err = nullptr;
    if (sqlite3_exec(db, sql, nullptr, nullptr, &err) != SQLITE_OK) {
        std::string msg = err ? err : "unknown error";
        sqlite3_free(err);
        throw std::runtime_error("Database: SQL error: " + msg);
    }
}

Database::Database(const std::string& path) {
    if (sqlite3_open(path.c_str(), &db_) != SQLITE_OK) {
        const std::string msg = db_ ? sqlite3_errmsg(db_) : "cannot open";
        sqlite3_close(db_);
        db_ = nullptr;
        throw std::runtime_error("Database: cannot open '" + path + "': " + msg);
    }
    try {
        exec(db_, "PRAGMA foreign_keys = ON;");
        refuseLegacyPythonSchema();
        migrate(*this);
    } catch (...) {
        sqlite3_close(db_);
        db_ = nullptr;
        throw;
    }
}

void Database::refuseLegacyPythonSchema() const {
    // The old Python tool's `tracks` table has a file_path column.
    sqlite3_stmt* st = nullptr;
    bool legacy = false;
    if (sqlite3_prepare_v2(db_, "PRAGMA table_info(tracks);", -1, &st, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            const auto* n = sqlite3_column_text(st, 1);
            if (n && std::string(reinterpret_cast<const char*>(n)) == "file_path") legacy = true;
        }
    }
    sqlite3_finalize(st);
    if (legacy)
        throw std::runtime_error(
            "Database: ancienne base (schema Python): utiliser l'import "
            "(legacy Python preset-builder database, use the import command)");
}

Database::~Database() {
    if (db_) sqlite3_close(db_);
}

sqlite3* Database::handle() const { return db_; }

int Database::schemaVersion() const {
    sqlite3_stmt* st = nullptr;
    int v = 0;
    if (sqlite3_prepare_v2(db_, "PRAGMA user_version;", -1, &st, nullptr) == SQLITE_OK &&
        sqlite3_step(st) == SQLITE_ROW)
        v = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
    return v;
}

std::filesystem::path Database::defaultPath(const SpellboundDirs& dirs) {
    if (dirs.userRoot.empty())
        throw std::runtime_error("Database: cannot resolve the user data directory");
    std::filesystem::create_directories(dirs.userRoot);
    return dirs.userRoot / "preset_builder.db";
}

std::filesystem::path Database::defaultPath() {
    return defaultPath(audioplugins::common::analysis::currentDirs());
}

} // namespace pb
