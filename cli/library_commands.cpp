#include "library_commands.hpp"

#include "preset_builder/adapters/database.hpp"
#include "preset_builder/adapters/sqlite_preset_repository.hpp"
#include "preset_builder/adapters/sqlite_track_repository.hpp"
#include "preset_builder/services/legacy_import_service.hpp"
#include "preset_builder/services/reanalysis_service.hpp"
#include "preset_builder/services/reanalysis_summary.hpp"
#include "preset_builder/services/supersede_service.hpp"

#include <algorithm>
#include <atomic>
#include <exception>
#include <filesystem>
#include <ostream>
#include <vector>

namespace mtcli {

int importLegacy(const std::string& dbPath, const std::string& legacyPath,
                 std::ostream& out, std::ostream& err, bool force) {
    try {
        const std::string from = legacyPath.empty() ? pb::LegacyImportService::defaultLegacyPath()
                                                    : legacyPath;
        if (!std::filesystem::exists(from)) {
            err << "erreur : ancienne base introuvable : " << from << '\n';
            return kExitError;
        }
        pb::Database db(dbPath);
        pb::SqliteTrackRepository tracks(db);
        pb::SqlitePresetRepository presets(db);
        const auto r = pb::LegacyImportService(db).import(from, tracks, presets, {}, force);
        if (r.alreadyImported) {
            err << "erreur : l'ancienne base a déjà été importée. Utilisez --force pour "
                   "n'ajouter que les presets manquants (rien n'est modifié ni supprimé).\n";
            return kExitError;
        }
        if (!r.error.empty()) {
            err << "erreur : " << r.error << '\n';
            return kExitError;
        }
        out << "Import depuis " << from << " : " << r.tracks << " pistes, "
            << r.presets << " presets, " << r.links << " liens ; "
            << r.skippedDuplicates << " doublons ignorés, "
            << r.skippedNoHash << " sans empreinte ignorées.\n";
        if (r.tracks > 0)
            out << "Lancez « library reanalyse » pour ré-analyser les pistes importées.\n";
        return kExitOk;
    } catch (const std::exception& e) {
        err << "erreur : " << e.what() << '\n';
        return kExitError;
    }
}

int reanalyse(const std::string& dbPath, unsigned jobs, std::ostream& out, std::ostream& err) {
    try {
        pb::Database db(dbPath);
        pb::SqliteTrackRepository tracks(db);
        const std::atomic<bool> noCancel{false};
        const auto r = pb::ReanalysisService{}.run(tracks, nullptr, noCancel, jobs);
        out << pb::summarize(r);
        const int pending = pb::pendingCount(r);
        return pending > 0 ? kExitPending : kExitOk;
    } catch (const std::exception& e) {
        err << "erreur : " << e.what() << '\n';
        return kExitError;
    }
}

int supersedeList(const std::string& dbPath, std::ostream& out, std::ostream& err) {
    try {
        pb::Database db(dbPath);
        pb::SqliteTrackRepository tracks(db);
        const pb::SupersedeService svc;
        const auto found = svc.findAllPairs(tracks);
        const size_t pairs = found.size();
        for (const auto& p : found)
            out << p.oldLossy.path << " \xE2\x86\x92 " << p.newLossless.path << '\n';
        if (pairs == 0) out << "Aucun remplacement possible.\n";
        return kExitOk;
    } catch (const std::exception& e) {
        err << "erreur : " << e.what() << '\n';
        return kExitError;
    }
}

} // namespace mtcli
