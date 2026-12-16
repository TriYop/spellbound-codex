#include "preset_builder/services/supersede_service.hpp"

#include <cmath>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>

namespace pb {

namespace {

constexpr double kMaxDurationGapSec = 3.0;

bool nonEmpty(const std::optional<std::string>& s) { return s && !s->empty(); }

// ASCII only, matching SQLite's LOWER() used by findByMetadata.
std::string asciiLower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

// Whether a track may take part in a replacement, on either side. Title/artist
// guessed from the file name are too weak to justify deleting a track, and an
// unknown duration cannot be compared.
bool isComparable(const Track& t) {
    return t.metadata.source != MetadataSource::filename && t.durationSec > 0.0 &&
           nonEmpty(t.metadata.title) && nonEmpty(t.metadata.artist);
}

using SongKey = std::pair<std::string, std::string>;  // title, artist

// Precondition: isComparable(t).
SongKey songKey(const Track& t) {
    return {asciiLower(*t.metadata.title), asciiLower(*t.metadata.artist)};
}

bool durationsMatch(const Track& a, const Track& b) {
    return std::abs(a.durationSec - b.durationSec) <= kMaxDurationGapSec;
}

} // namespace

std::vector<Track> SupersedeService::findCandidates(const Track& newLossless,
                                                    const TrackRepository& tracks) const {
    if (newLossless.codec != Codec::Lossless || !isComparable(newLossless)) return {};

    std::vector<Track> out;
    for (auto& c : tracks.findByMetadata(*newLossless.metadata.title,
                                         *newLossless.metadata.artist)) {
        if (c.id == newLossless.id || c.codec != Codec::Lossy || !isComparable(c)) continue;
        if (songKey(c) != songKey(newLossless) || !durationsMatch(c, newLossless)) continue;
        out.push_back(std::move(c));
    }
    return out;
}

std::vector<SupersedePair> SupersedeService::findAllPairs(const TrackRepository& tracks) const {
    // One scan, grouped in memory: this runs on the UI thread.
    const auto all = tracks.search({});
    std::map<SongKey, std::vector<const Track*>> lossless;
    for (const auto& t : all)
        if (t.codec == Codec::Lossless && isComparable(t)) lossless[songKey(t)].push_back(&t);

    // One pair per lossy track, so a lossy file with several lossless twins can
    // never yield conflicting replacements. The twin with the smallest hash
    // wins; pairs are ordered by the lossy track's hash.
    std::map<std::string, SupersedePair> byOld;
    for (const auto& old : all) {
        if (old.codec != Codec::Lossy || !isComparable(old)) continue;
        const auto group = lossless.find(songKey(old));
        if (group == lossless.end()) continue;
        const Track* best = nullptr;
        for (const Track* t : group->second)
            if (durationsMatch(old, *t) && (!best || t->id.hash < best->id.hash)) best = t;
        if (best) byOld.emplace(old.id.hash, SupersedePair{old, *best});
    }

    std::vector<SupersedePair> pairs;
    pairs.reserve(byOld.size());
    for (auto& [hash, pair] : byOld) pairs.push_back(std::move(pair));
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
