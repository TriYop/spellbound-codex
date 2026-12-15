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
    static std::filesystem::path defaultPath();
    static std::filesystem::path defaultPath(
        const audioplugins::common::analysis::SpellboundDirs& dirs);

private:
    sqlite3* db_ = nullptr;

    void refuseLegacyPythonSchema() const;
};

} // namespace pb
