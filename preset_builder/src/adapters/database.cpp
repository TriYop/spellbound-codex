#include "preset_builder/adapters/database.hpp"

#include "preset_builder/adapters/schema_migrations.hpp"

#include <audioplugins/common/analysis/SpellboundPaths.h>
#include <sqlite3.h>
#include <cstdlib>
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

namespace {

// Copies `src` into a fresh `dst` with the online backup API. The source is
// opened read-only; the copy is written to a temporary file and renamed into
// place, so an interrupted adoption never leaves a half-written database that
// would block a later retry.
void adoptDatabase(const std::filesystem::path& src, const std::filesystem::path& dst) {
    namespace fs = std::filesystem;
    const fs::path tmp = dst.string() + ".adopting";
    std::error_code ec;
    fs::remove(tmp, ec);

    sqlite3* from = nullptr;
    sqlite3* to   = nullptr;
    auto closeAll = [&] {
        if (to)   sqlite3_close(to);
        if (from) sqlite3_close(from);
        to = from = nullptr;
    };
    auto fail = [&](const std::string& what) {
        closeAll();
        std::error_code e;
        fs::remove(tmp, e);
        throw std::runtime_error("Database: cannot adopt '" + src.string() + "': " + what);
    };

    if (sqlite3_open_v2(src.string().c_str(), &from, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK)
        fail(from ? sqlite3_errmsg(from) : "cannot open");
    if (sqlite3_open_v2(tmp.string().c_str(), &to,
                        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK)
        fail(to ? sqlite3_errmsg(to) : "cannot create copy");
    sqlite3_backup* b = sqlite3_backup_init(to, "main", from, "main");
    if (!b) fail(sqlite3_errmsg(to));
    const int rc = sqlite3_backup_step(b, -1);
    sqlite3_backup_finish(b);
    if (rc != SQLITE_DONE) fail(sqlite3_errstr(rc));
    closeAll();

    fs::rename(tmp, dst, ec);
    if (ec) { fs::remove(tmp, ec); throw std::runtime_error("Database: cannot adopt: rename failed"); }
}

} // namespace

std::filesystem::path Database::legacyCppDbPath(const char* xdgConfigHome, const char* home) {
    if (xdgConfigHome && *xdgConfigHome)
        return std::filesystem::path(xdgConfigHome) / "MasterTweak" / "preset_builder.db";
    if (home && *home)
        return std::filesystem::path(home) / ".config" / "MasterTweak" / "preset_builder.db";
    return {};
}

std::filesystem::path Database::defaultPath(const SpellboundDirs& dirs,
                                            const std::filesystem::path& legacyCppDb) {
    if (dirs.userRoot.empty())
        throw std::runtime_error("Database: cannot resolve the user data directory");
    std::filesystem::create_directories(dirs.userRoot);
    const auto path = dirs.userRoot / "preset_builder.db";
    std::error_code ec;
    if (!legacyCppDb.empty() && !std::filesystem::exists(path, ec) &&
        std::filesystem::is_regular_file(legacyCppDb, ec))
        adoptDatabase(legacyCppDb, path);
    return path;
}

std::filesystem::path Database::defaultPath(const SpellboundDirs& dirs) {
    const char* xdg  = std::getenv("XDG_CONFIG_HOME");
    const char* home = std::getenv("HOME");
    auto legacy = legacyCppDbPath(xdg, home);
    // The C++ GUI on main ignored XDG_CONFIG_HOME: fall back to ~/.config.
    std::error_code ec;
    if (!legacy.empty() && !std::filesystem::exists(legacy, ec))
        legacy = legacyCppDbPath(nullptr, home);
    return defaultPath(dirs, legacy);
}

std::filesystem::path Database::defaultPath() {
    return defaultPath(audioplugins::common::analysis::currentDirs());
}

} // namespace pb
