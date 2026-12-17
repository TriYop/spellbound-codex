#include "preset_builder/services/reanalysis_summary.hpp"

#include <algorithm>
#include <sstream>
#include <vector>

namespace pb {

namespace {

constexpr size_t kMaxListed = 20;

void list(std::ostringstream& o, const char* title, const std::vector<std::string>& items) {
    if (items.empty()) return;
    o << title << " (" << items.size() << ") :\n";
    const size_t shown = std::min(items.size(), kMaxListed);
    for (size_t i = 0; i < shown; ++i) o << "  " << items[i] << '\n';
    if (items.size() > shown) o << "  \xE2\x80\xA6 " << (items.size() - shown) << " autres\n";
}

} // namespace

std::string summarize(const ReanalysisReport& r) {
    std::ostringstream o;
    o << (r.cancelled ? "Ré-analyse annulée : " : "Ré-analyse terminée : ")
      << r.done << (r.done > 1 ? " pistes traitées, " : " piste traitée, ")
      << r.missingFile << " fichier(s) manquant(s), " << r.hashMismatch << " modifié(s), "
      << r.failed << " en échec.\n";
    const int pending = pendingCount(r);
    if (pending > 0)
        o << pending << (pending > 1 ? " pistes restent" : " piste reste") << " en attente.\n";
    list(o, "Fichiers manquants", r.missingPaths);
    list(o, "Fichiers modifiés", r.mismatchPaths);
    list(o, "Échecs", r.failedMessages);
    return o.str();
}

} // namespace pb
