#include "preset_builder/adapters/in_memory_track_index.hpp"

#include "preset_builder/services/similarity_service.hpp"

#include <algorithm>
#include <limits>

namespace pb {

namespace {

// Mean of the seeds' analyses. Optional dimensions (and lra, absent when 0)
// are kept only if every seed has them.
TrackAnalysis centroidOf(const std::vector<const TrackAnalysis*>& seeds) {
    TrackAnalysis c;
    const float n = static_cast<float>(seeds.size());
    c.overallRmsDb = 0.f;
    c.overallCorr  = 0.f;
    float lraSum = 0.f;
    bool  allLra = true;
    float lufs = 0.f, plr = 0.f, tp = 0.f;
    bool  allLufs = true, allPlr = true, allTp = true;
    std::array<float, 7> width{};
    std::array<bool, 7>  allWidth;
    allWidth.fill(true);

    for (const auto* s : seeds) {
        for (size_t i = 0; i < 7; ++i) {
            c.bandRmsDb[i]       += s->bandRmsDb[i] / n;
            c.bandCorr[i]        += s->bandCorr[i] / n;
            c.bandTransientDb[i] += s->bandTransientDb[i] / n;
            if (s->bandWidthDb[i]) width[i] += *s->bandWidthDb[i] / n;
            else allWidth[i] = false;
        }
        c.overallRmsDb += s->overallRmsDb / n;
        c.overallCorr  += s->overallCorr / n;
        if (s->lra > 0.f) lraSum += s->lra / n; else allLra = false;
        if (s->integratedLufs) lufs += *s->integratedLufs / n; else allLufs = false;
        if (s->plrDb)          plr  += *s->plrDb / n;          else allPlr  = false;
        if (s->truePeakDbtp)   tp   += *s->truePeakDbtp / n;   else allTp   = false;
    }
    c.lra = allLra ? lraSum : 0.f;
    if (allLufs) c.integratedLufs = lufs;
    if (allPlr)  c.plrDb = plr;
    if (allTp)   c.truePeakDbtp = tp;
    for (size_t i = 0; i < 7; ++i)
        if (allWidth[i]) c.bandWidthDb[i] = width[i];
    return c;
}

} // namespace

InMemoryTrackIndex::InMemoryTrackIndex(std::vector<Track> tracks)
    : tracks_(std::move(tracks)) {}

std::vector<Neighbor> InMemoryTrackIndex::nearestToSelection(
    const std::vector<TrackId>& seedIds, size_t k) const
{
    if (k == 0 || seedIds.empty()) return {};

    std::vector<const TrackAnalysis*> seeds;
    std::vector<const Track*>         seedTracks;
    for (const auto& id : seedIds) {
        auto it = std::find_if(tracks_.begin(), tracks_.end(),
                               [&](const Track& t) { return t.id == id; });
        if (it == tracks_.end()) continue;
        if (std::find(seedTracks.begin(), seedTracks.end(), &*it) != seedTracks.end())
            continue;  // duplicate seed
        seedTracks.push_back(&*it);
        seeds.push_back(&it->analysis);
    }
    if (seeds.empty()) return {};

    const TrackAnalysis centroid = centroidOf(seeds);

    std::vector<Neighbor> out;
    for (const auto& t : tracks_) {
        if (std::find(seedTracks.begin(), seedTracks.end(), &t) != seedTracks.end())
            continue;
        Neighbor n;
        n.id = t.id;
        n.distToCentroid = SimilarityService::distance(t.analysis, centroid);
        n.distToNearestSeed = std::numeric_limits<float>::max();
        for (const auto* s : seeds)
            n.distToNearestSeed =
                std::min(n.distToNearestSeed, SimilarityService::distance(t.analysis, *s));
        out.push_back(std::move(n));
    }

    std::sort(out.begin(), out.end(), [](const Neighbor& a, const Neighbor& b) {
        if (a.distToCentroid != b.distToCentroid) return a.distToCentroid < b.distToCentroid;
        return a.id.hash < b.id.hash;
    });
    if (out.size() > k) out.resize(k);
    return out;
}

} // namespace pb
