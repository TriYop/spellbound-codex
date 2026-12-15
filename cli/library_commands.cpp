#include "library_commands.hpp"

#include "preset_builder/adapters/database.hpp"
#include "preset_builder/adapters/sqlite_preset_repository.hpp"
#include "preset_builder/adapters/sqlite_track_repository.hpp"
#include "preset_builder/services/legacy_import_service.hpp"
#include "preset_builder/services/reanalysis_service.hpp"
#include "preset_builder/services/supersede_service.hpp"

#include <algorithm>
#include <atomic>
#include <exception>
#include <filesystem>
#include <ostream>
#include <vector>

namespace mtcli {

namespace {

constexpr size_t kMaxListed = 20;

const char* plural(int n, const char* one, const char* many) { return n > 1 ? many : one; }

void printList(std::ostream& out, const char* title, const std::vector<std::string>& items) {
    if (items.empty()) return;
    out << title << " (" << items.size() << ") :\n";
    const size_t shown = std::min(items.size(), kMaxListed);
    for (size_t i = 0; i < shown; ++i) out << "  " << items[i] << '\n';
    if (items.size() > shown) out << "  … " << (items.size() - shown) << " autres\n";
}

} // namespace

int importLegacy(const std::string& dbPath, const std::string& legacyPath,
                 std::ostream& out, std::ostream& err) {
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
        const auto r = pb::LegacyImportService(db).import(from, tracks, presets);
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
        out << "Ré-analyse : " << r.done << ' ' << plural(r.done, "piste", "pistes")
            << " traitée(s), " << r.missingFile << " fichier(s) manquant(s), "
            << r.hashMismatch << " modifié(s), " << r.failed << " en échec.\n";
        printList(out, "Fichiers manquants", r.missingPaths);
        printList(out, "Fichiers modifiés", r.mismatchPaths);
        printList(out, "Échecs", r.failedMessages);
        const int pending = r.missingFile + r.hashMismatch + r.failed;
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
        int pairs = 0;
        for (const auto& t : tracks.search({})) {
            if (t.codec != pb::Codec::Lossless) continue;
            for (const auto& old : svc.findCandidates(t, tracks)) {
                out << old.path << " \xE2\x86\x92 " << t.path << '\n';
                ++pairs;
            }
        }
        if (pairs == 0) out << "Aucun remplacement possible.\n";
        return kExitOk;
    } catch (const std::exception& e) {
        err << "erreur : " << e.what() << '\n';
        return kExitError;
    }
}

} // namespace mtcli
