#pragma once

#include <iosfwd>
#include <string>

namespace mtcli {

// Exit codes shared by every `library` subcommand.
inline constexpr int kExitOk      = 0;
inline constexpr int kExitError   = 1;
inline constexpr int kExitPending = 2;  // finished, but tracks remain pending

// `library import-legacy [--from PATH] [--force]`: empty legacyPath = default
// location. One-shot: refused (kExitError) once imported unless `force`, which
// only adds legacy presets not imported yet (never rewrites anything).
int importLegacy(const std::string& dbPath, const std::string& legacyPath,
                 std::ostream& out, std::ostream& err, bool force = false);

// `library reanalyse [--jobs N]`: jobs 0 = hardware_concurrency.
// Returns kExitPending if any track is still pending afterwards.
int reanalyse(const std::string& dbPath, unsigned jobs,
              std::ostream& out, std::ostream& err);

// `library supersede --list`: read-only "old -> new" listing.
int supersedeList(const std::string& dbPath, std::ostream& out, std::ostream& err);

} // namespace mtcli
