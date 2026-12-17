#pragma once

#include <functional>
#include <vector>

struct sqlite3;

namespace pb {

class Database;

// One ordered schema step. `apply` runs inside a transaction together with the
// user_version bump; throwing rolls both back.
struct Migration {
    int                          version;
    std::function<void(sqlite3*)> apply;
};

// v1 = historical C++ schema, v2 = codec/duration/loudness/width columns.
const std::vector<Migration>& builtinMigrations();
int latestSchemaVersion();

// Applies every migration newer than the database's user_version.
void migrate(Database& db);
void migrate(Database& db, const std::vector<Migration>& migrations);

} // namespace pb
