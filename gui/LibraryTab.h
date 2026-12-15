#pragma once

#include <QThread>
#include <QWidget>
#include <atomic>

#include "preset_builder/services/reanalysis_service.hpp"

namespace gui {
struct PresetBuilderCtx;
}

QT_BEGIN_NAMESPACE
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
QT_END_NAMESPACE

namespace gui {

// Runs ReanalysisService off the UI thread; progress is delivered through a
// queued signal, cancellation through an atomic flag.
class ReanalysisWorker : public QThread {
    Q_OBJECT
public:
    explicit ReanalysisWorker(PresetBuilderCtx& ctx, QObject* parent = nullptr);
    void requestStop() { cancel_.store(true, std::memory_order_relaxed); }
    void reset() { cancel_.store(false, std::memory_order_relaxed); }

signals:
    void progress(int done, int total);
    void reportReady(pb::ReanalysisReport report);

protected:
    void run() override;

private:
    PresetBuilderCtx& ctx_;
    std::atomic<bool> cancel_{false};
};

// Library maintenance: legacy import, re-analysis, lossy -> lossless
// replacement. Holds no business logic: everything is delegated to services.
class LibraryTab : public QWidget {
    Q_OBJECT
public:
    explicit LibraryTab(PresetBuilderCtx& ctx, QWidget* parent = nullptr);

    bool isWorkerRunning() const;
    void waitForWorker();

signals:
    void libraryChanged();
    void busy(bool active);  // other tabs share the DB: disabled meanwhile

private slots:
    void onImportLegacy();
    void onReanalyse();
    void onProgress(int done, int total);
    void onReport(pb::ReanalysisReport report);
    void onSupersede();

private:
    PresetBuilderCtx& ctx_;
    ReanalysisWorker* worker_ = nullptr;
    bool importDone_ = false;  // a legacy import succeeded in this session

    QPushButton*  importBtn_    = nullptr;
    QPushButton*  reanalyseBtn_ = nullptr;
    QPushButton*  cancelBtn_    = nullptr;
    QPushButton*  supersedeBtn_ = nullptr;
    QProgressBar* progress_     = nullptr;
    QPlainTextEdit* status_     = nullptr;
};

} // namespace gui
