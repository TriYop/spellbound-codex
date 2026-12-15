#include "preset_builder/services/reanalysis_service.hpp"

#include "mastertweak/analysis.hpp"
#include "mastertweak/codec_correction.hpp"
#include "mastertweak/io.hpp"
#include "preset_builder/services/sha256_file.hpp"

#include <algorithm>
#include <filesystem>
#include <mutex>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace pb {

namespace {

TrackAnalysis toTrackAnalysis(const mt::AnalysisSnapshot& snap) {
    TrackAnalysis a;
    for (size_t i = 0; i < 7; ++i) {
        a.bandRmsDb[i]       = snap.bands[i].avgRmsDb;
        a.bandCorr[i]        = snap.bands[i].correlation;
        a.bandTransientDb[i] = snap.bands[i].crestDb;
        a.bandWidthDb[i]     = snap.bands[i].widthDb;
    }
    a.overallRmsDb   = snap.overallAvgDb;
    a.overallCorr    = snap.overallCorr;
    a.lra            = snap.lraLu;
    a.integratedLufs = snap.integratedLufs;
    a.plrDb          = snap.plrDb;
    a.truePeakDbtp   = snap.truePeakDbtp;
    return a;
}

} // namespace

ReanalysisReport ReanalysisService::run(TrackRepository& repo,
                                        std::function<void(int, int)> progress,
                                        const std::atomic<bool>& cancel) const {
    const std::vector<Track> pending = repo.listNeedingReanalysis();
    const int total = static_cast<int>(pending.size());

    ReanalysisReport report;
    int processed = 0;
    std::mutex mutex;  // guards report, processed, progress and all repo writes
    std::atomic<size_t> next{0};

    auto finish = [&](int ReanalysisReport::*counter) {
        std::lock_guard lk(mutex);
        ++(report.*counter);
        ++processed;
        if (progress) progress(processed, total);
    };

    auto processTrack = [&](const Track& track) {
        std::error_code ec;
        if (!fs::is_regular_file(track.path, ec)) { finish(&ReanalysisReport::missingFile); return; }

        try {
            if (sha256File(track.path) != track.id.hash) {
                finish(&ReanalysisReport::hashMismatch);
                return;
            }
            if (cancel.load(std::memory_order_relaxed)) return;

            const auto audio = mt::readAudioFile(track.path);
            if (!audio) { finish(&ReanalysisReport::failed); return; }

            const auto snap = mt::analyseFile(*audio);
            auto analysis   = toTrackAnalysis(snap);
            if (audio->sourceFormat == mt::SourceFormat::mp3 ||
                audio->sourceFormat == mt::SourceFormat::ogg) {
                const auto corr = mt::computeCodecCorrection(*audio);
                for (size_t j = 0; j < 7; ++j) analysis.bandRmsDb[j] += corr[j];
            }
            const double duration = audio->sampleRate > 0
                ? static_cast<double>(audio->numFrames) / audio->sampleRate : 0.0;

            std::lock_guard lk(mutex);
            repo.updateAnalysis(track.id, analysis, duration, codecFromPath(track.path));
            ++report.done;
            ++processed;
            if (progress) progress(processed, total);
        } catch (...) {
            finish(&ReanalysisReport::failed);
        }
    };

    auto worker = [&]() {
        while (!cancel.load(std::memory_order_relaxed)) {
            const size_t i = next.fetch_add(1, std::memory_order_relaxed);
            if (i >= pending.size()) break;
            processTrack(pending[i]);
        }
    };

    const size_t hw = std::max(1u, std::thread::hardware_concurrency());
    const size_t nThreads = std::min(hw, std::max<size_t>(pending.size(), 1));
    std::vector<std::thread> threads;
    for (size_t t = 1; t < nThreads; ++t) threads.emplace_back(worker);
    worker();
    for (auto& t : threads) t.join();
    return report;
}

} // namespace pb
