#include "preset_builder/adapters/database.hpp"
#include "preset_builder/adapters/sqlite_track_repository.hpp"
#include "preset_builder/services/reanalysis_service.hpp"
#include "preset_builder/services/reanalysis_summary.hpp"

#include <CLI11.hpp>

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <string>

// Forces a full re-analysis of every track: flags them all needs_reanalysis,
// then runs the resumable ReanalysisService (same engine as
// `mastertweak library reanalyse`, which only handles already-flagged tracks).
int main(int argc, char** argv) {
    namespace fs = std::filesystem;

    CLI::App app{"mastertweak-backfill-analysis — re-analyse all tracks in the preset builder DB\n"
                 "Flags every track for re-analysis, then re-analyses them (resumable)."};

    std::string dbPath;
    app.add_option("--db", dbPath,
                   "Path to preset_builder.db (default: the Spellbound user data dir)");

    bool dryRun = false;
    app.add_flag("--dry-run", dryRun,
                 "Print track count and exit without re-analysing");

    unsigned jobs = 0;
    app.add_option("--jobs,-j", jobs, "Worker threads (default: all cores)");

    CLI11_PARSE(app, argc, argv);

    try {
        if (dbPath.empty()) dbPath = pb::Database::defaultPath().string();
        if (!fs::exists(dbPath)) {
            std::fprintf(stderr, "error: DB not found: %s\n", dbPath.c_str());
            return 1;
        }

        std::printf("DB: %s%s\n", dbPath.c_str(), dryRun ? " [dry run]" : "");
        std::fflush(stdout);

        pb::Database              db(dbPath);
        pb::SqliteTrackRepository repo(db);
        auto tracks = repo.search({});

        if (dryRun) {
            std::printf("Would reanalyse %zu track(s).\n", tracks.size());
            return 0;
        }

        for (auto& t : tracks) {
            if (t.needsReanalysis) continue;
            t.needsReanalysis = true;
            repo.save(t);  // upsert: keeps preset memberships
        }

        std::printf("Reanalysing %zu track(s)...\n", tracks.size());
        std::fflush(stdout);
        const std::atomic<bool> noCancel{false};
        const auto report = pb::ReanalysisService{}.run(
            repo,
            [](int done, int total) {
                std::printf("  [%4d/%4d]\n", done, total);
                std::fflush(stdout);
            },
            noCancel, jobs);
        std::printf("\n%s", pb::summarize(report).c_str());
        return report.failed > 0 ? 1 : (pb::pendingCount(report) > 0 ? 2 : 0);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
