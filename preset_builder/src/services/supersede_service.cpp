#include "preset_builder/services/supersede_service.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <stdexcept>
#include <string>

namespace pb {

namespace {

constexpr double kMaxDurationGapSec = 3.0;

bool nonEmpty(const std::optional<std::string>& s) { return s && !s->empty(); }

bool equalsIgnoreCase(const std::string& a, const std::string& b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](unsigned char x, unsigned char y) {
               return std::tolower(x) == std::tolower(y);
           });
}

} // namespace

std::vector<Track> SupersedeService::findCandidates(const Track& newLossless,
                                                    const TrackRepository& tracks) const {
    if (newLossless.codec != Codec::Lossless) return {};
    if (newLossless.durationSec <= 0.0) return {};  // unknown duration: cannot compare
    if (!nonEmpty(newLossless.metadata.title) || !nonEmpty(newLossless.metadata.artist))
        return {};

    std::vector<Track> out;
    for (auto& c : tracks.findByMetadata(*newLossless.metadata.title,
                                         *newLossless.metadata.artist)) {
        if (c.id == newLossless.id) continue;
        if (c.codec != Codec::Lossy) continue;
        if (!nonEmpty(c.metadata.title) || !nonEmpty(c.metadata.artist)) continue;
        if (!equalsIgnoreCase(*c.metadata.title, *newLossless.metadata.title) ||
            !equalsIgnoreCase(*c.metadata.artist, *newLossless.metadata.artist)) continue;
        if (c.durationSec <= 0.0) continue;
        if (std::abs(c.durationSec - newLossless.durationSec) > kMaxDurationGapSec) continue;
        out.push_back(std::move(c));
    }
    return out;
}

std::vector<SupersedePair> SupersedeService::findAllPairs(const TrackRepository& tracks) const {
    std::vector<SupersedePair> pairs;
    for (const auto& t : tracks.search({})) {
        if (t.codec != Codec::Lossless) continue;
        for (auto& old : findCandidates(t, tracks)) pairs.push_back({std::move(old), t});
    }
    return pairs;
}

void SupersedeService::apply(const TrackId& oldLossy, const TrackId& newLossless,
                             TrackRepository& tracks, PresetRepository& presets) const {
    if (oldLossy == newLossless)
        throw std::invalid_argument("supersede: old and new track are the same");
    const auto oldTrack = tracks.find(oldLossy);
    const auto newTrack = tracks.find(newLossless);
    if (!oldTrack || oldTrack->codec != Codec::Lossy)
        throw std::invalid_argument("supersede: old track must exist and be lossy");
    if (!newTrack || newTrack->codec != Codec::Lossless)
        throw std::invalid_argument("supersede: new track must exist and be lossless");

    // Memberships first, then the delete: TrackRepository::remove cascades
    // preset_tracks, so the reverse order would lose them. replaceTrackInPresets
    // is atomic (savepoint) and idempotent, and the old track still exists if
    // anything fails afterwards, so no state can lose a membership.
    presets.replaceTrackInPresets(oldLossy, newLossless);
    tracks.remove(oldLossy);
}

} // namespace pb
