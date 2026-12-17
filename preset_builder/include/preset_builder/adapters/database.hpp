#pragma once

#include <filesystem>
#include <string>

struct sqlite3;  // forward declaration

namespace audioplugins::common::analysis { struct SpellboundDirs; }

namespace pb {

// RAII wrapper for a SQLite3 database connection.
// Opens the connection and brings the schema to the latest version
// (PRAGMA user_version, see schema_migrations.hpp).
// Throws if the file holds the legacy Python preset-builder schema.
// Use ":memory:" as path for in-memory databases in tests.
class Database {
public:
    explicit Database(const std::string& path);
    ~Database();

    Database(const Database&)            = delete;
    Database& operator=(const Database&) = delete;

    sqlite3* handle() const;
    int schemaVersion() const;  // PRAGMA user_version

    // <userRoot>/preset_builder.db ; creates the directory.
    // One-time adoption: when that file does not exist yet but the database
    // of the pre-Spellbound C++ GUI (`legacyCppDb`, user_version 0) does, it
    // is copied there first with the SQLite backup API (source opened
    // read-only, never modified); opening the copy then migrates it (v0 -> v2,
    // rows flagged needs_reanalysis). An existing new database is never
    // overwritten. An empty `legacyCppDb` disables adoption.
    static std::filesystem::path defaultPath(
        const audioplugins::common::analysis::SpellboundDirs& dirs,
        const std::filesystem::path& legacyCppDb);
    // Adopts from legacyCppDbPath() of the environment (XDG_CONFIG_HOME, then
    // ~/.config, which is where the C++ GUI on main wrote it).
    static std::filesystem::path defaultPath(
        const audioplugins::common::analysis::SpellboundDirs& dirs);
    static std::filesystem::path defaultPath();

    // <xdgConfigHome or home/.config>/MasterTweak/preset_builder.db ; empty
    // when neither is set. Pure: does not touch the filesystem.
    static std::filesystem::path legacyCppDbPath(const char* xdgConfigHome, const char* home);

private:
    sqlite3* db_ = nullptr;

    void refuseLegacyPythonSchema() const;
};

} // namespace pb
