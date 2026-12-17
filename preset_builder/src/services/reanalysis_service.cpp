#include "preset_builder/services/reanalysis_service.hpp"

#include "mastertweak/io.hpp"
#include "preset_builder/services/sha256_file.hpp"
#include "preset_builder/services/track_analyzer.hpp"

#include <algorithm>
#include <filesystem>
#include <mutex>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace pb {

ReanalysisReport ReanalysisService::run(TrackRepository& repo,
                                        std::function<void(int, int)> progress,
                                        const std::atomic<bool>& cancel,
                                        unsigned jobs) const {
    const std::vector<Track> pending = repo.listNeedingReanalysis();
    const int total = static_cast<int>(pending.size());

    ReanalysisReport report;
    int processed = 0;
    std::mutex mutex;  // guards report, processed, progress and all repo writes
    std::atomic<size_t> next{0};

    // Caller holds the lock. A throwing progress callback must not escape.
    auto notify = [&] {
        if (!progress) return;
        try { progress(processed, total); } catch (...) {}
    };
    auto finish = [&](const Track& t, int ReanalysisReport::*counter, const std::string& reason) {
        std::lock_guard lk(mutex);
        ++(report.*counter);
        if (counter == &ReanalysisReport::missingFile)  report.missingPaths.push_back(t.path);
        if (counter == &ReanalysisReport::hashMismatch) report.mismatchPaths.push_back(t.path);
        if (counter == &ReanalysisReport::failed)       report.failedMessages.push_back(t.path + ": " + reason);
        ++processed;
        notify();
    };

    auto processTrack = [&](const Track& track) {
        std::error_code ec;
        if (!fs::is_regular_file(track.path, ec)) {
            finish(track, &ReanalysisReport::missingFile, {});
            return;
        }

        try {
            if (sha256File(track.path) != track.id.hash) {
                finish(track, &ReanalysisReport::hashMismatch, {});
                return;
            }
            if (cancel.load(std::memory_order_relaxed)) return;

            std::string err;
            const auto audio = mt::readAudioFile(track.path, &err);
            if (!audio) { finish(track, &ReanalysisReport::failed, "read failed: " + err); return; }

            const auto analysis = analyseAudio(*audio);
            const double duration = durationSeconds(*audio);

            std::lock_guard lk(mutex);
            // Re-check under the lock: once cancelled, no further write starts.
            if (cancel.load(std::memory_order_relaxed)) return;
            repo.updateAnalysis(track.id, analysis, duration, codecFromPath(track.path));
            ++report.done;  // counted only once the write succeeded
            ++processed;
            notify();       // swallows exceptions: cannot reach the catch below
        } catch (const std::exception& e) {
            finish(track, &ReanalysisReport::failed, e.what());
        } catch (...) {
            finish(track, &ReanalysisReport::failed, "unknown error");
        }
    };

    auto worker = [&]() {
        while (!cancel.load(std::memory_order_relaxed)) {
            const size_t i = next.fetch_add(1, std::memory_order_relaxed);
            if (i >= pending.size()) break;
            processTrack(pending[i]);
        }
    };

    // Joins on every exit path, including exceptions.
    struct Joiner {
        std::vector<std::thread> threads;
        ~Joiner() { for (auto& t : threads) if (t.joinable()) t.join(); }
    } joiner;

    const size_t hw = jobs > 0 ? jobs : std::max(1u, std::thread::hardware_concurrency());
    const size_t nThreads = std::min(hw, std::max<size_t>(pending.size(), 1));
    for (size_t t = 1; t < nThreads; ++t) {
        try { joiner.threads.emplace_back(worker); }
        catch (...) { break; }  // run with fewer workers; this thread still works
    }
    worker();
    for (auto& t : joiner.threads) t.join();
    report.cancelled = cancel.load(std::memory_order_relaxed);
    return report;
}

} // namespace pb
