#include "LibraryTab.h"
#include "PresetBuilderCtx.h"

#include "preset_builder/services/legacy_import_service.hpp"
#include "preset_builder/services/reanalysis_summary.hpp"
#include "preset_builder/services/supersede_service.hpp"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

Q_DECLARE_METATYPE(pb::ReanalysisReport)

namespace gui {

// ─── ReanalysisWorker ────────────────────────────────────────────────────────

ReanalysisWorker::ReanalysisWorker(PresetBuilderCtx& ctx, QObject* parent)
    : QThread(parent), ctx_(ctx) {}

void ReanalysisWorker::run() {
    const auto report = pb::ReanalysisService{}.run(
        ctx_.tracks, [this](int done, int total) { emit progress(done, total); }, cancel_);
    emit reportReady(report);
}

// ─── LibraryTab ──────────────────────────────────────────────────────────────

LibraryTab::LibraryTab(PresetBuilderCtx& ctx, QWidget* parent)
    : QWidget(parent), ctx_(ctx)
{
    qRegisterMetaType<pb::ReanalysisReport>("pb::ReanalysisReport");

    auto* vbox = new QVBoxLayout(this);

    importBtn_ = new QPushButton(QString::fromUtf8("Importer l'ancienne base"), this);
    const QString legacy = QString::fromStdString(pb::LegacyImportService::defaultLegacyPath());
    if (!QFile::exists(legacy)) {
        importBtn_->setEnabled(false);
        importBtn_->setToolTip(QString::fromUtf8("Aucune ancienne base trouvée : ") + legacy);
    }
    vbox->addWidget(importBtn_);

    auto* row = new QHBoxLayout;
    reanalyseBtn_ = new QPushButton(QString::fromUtf8("Ré-analyser"), this);
    cancelBtn_    = new QPushButton("Annuler", this);
    cancelBtn_->setEnabled(false);
    row->addWidget(reanalyseBtn_);
    row->addWidget(cancelBtn_);
    vbox->addLayout(row);

    progress_ = new QProgressBar(this);
    progress_->setRange(0, 1);
    progress_->setValue(0);
    vbox->addWidget(progress_);

    supersedeBtn_ = new QPushButton(QString::fromUtf8("Remplacer des versions avec perte…"), this);
    vbox->addWidget(supersedeBtn_);

    status_ = new QPlainTextEdit(this);
    status_->setReadOnly(true);
    vbox->addWidget(status_, 1);

    worker_ = new ReanalysisWorker(ctx_, this);
    connect(worker_, &ReanalysisWorker::progress, this, &LibraryTab::onProgress, Qt::QueuedConnection);
    connect(worker_, &ReanalysisWorker::reportReady, this, &LibraryTab::onReport, Qt::QueuedConnection);

    connect(importBtn_, &QPushButton::clicked, this, &LibraryTab::onImportLegacy);
    connect(reanalyseBtn_, &QPushButton::clicked, this, &LibraryTab::onReanalyse);
    connect(cancelBtn_, &QPushButton::clicked, this, [this] { worker_->requestStop(); });
    connect(supersedeBtn_, &QPushButton::clicked, this, &LibraryTab::onSupersede);
}

bool LibraryTab::isWorkerRunning() const { return worker_ && worker_->isRunning(); }

void LibraryTab::waitForWorker() {
    if (!worker_) return;
    worker_->requestStop();
    worker_->wait();
}

void LibraryTab::onImportLegacy() {
    // One-shot: once imported, a re-run only adds missing legacy presets and
    // must be confirmed explicitly.
    bool force = false;
    if (pb::LegacyImportService::alreadyImported(ctx_.presets)) {
        const auto answer = QMessageBox::question(
            this, "Import",
            QString::fromUtf8("L'ancienne base a déjà été importée.\n\nRelancer l'import en mode forcé ? "
                              "Seuls les presets absents (et leurs pistes) seront ajoutés ; rien n'est "
                              "modifié ni supprimé."),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes) return;
        force = true;
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const auto r = pb::LegacyImportService(ctx_.db).import(
        pb::LegacyImportService::defaultLegacyPath(), ctx_.tracks, ctx_.presets, {}, force);
    QApplication::restoreOverrideCursor();
    if (!r.error.empty()) {
        QMessageBox::warning(this, "Import", QString::fromStdString(r.error));
        return;
    }
    importDone_ = true;
    importBtn_->setEnabled(false);
    importBtn_->setToolTip(QString::fromUtf8("Ancienne base déjà importée"));
    status_->setPlainText(QString::fromUtf8("Import : %1 pistes, %2 presets, %3 liens ; %4 doublons ignorés, "
                                       "%5 sans empreinte ignorées. Lancez la ré-analyse.")
                         .arg(r.tracks).arg(r.presets).arg(r.links)
                         .arg(r.skippedDuplicates).arg(r.skippedNoHash));
    emit libraryChanged();
}

void LibraryTab::onReanalyse() {
    worker_->reset();
    importBtn_->setEnabled(false);
    reanalyseBtn_->setEnabled(false);
    supersedeBtn_->setEnabled(false);
    cancelBtn_->setEnabled(true);
    progress_->setRange(0, 0);  // busy until the first progress
    status_->setPlainText(QString::fromUtf8("Ré-analyse en cours…"));
    emit busy(true);
    worker_->start();
}

void LibraryTab::onProgress(int done, int total) {
    progress_->setRange(0, std::max(total, 1));
    progress_->setValue(done);
}

void LibraryTab::onReport(pb::ReanalysisReport r) {
    worker_->wait();
    cancelBtn_->setEnabled(false);
    reanalyseBtn_->setEnabled(true);
    supersedeBtn_->setEnabled(true);
    importBtn_->setEnabled(!importDone_ &&
                           QFile::exists(QString::fromStdString(pb::LegacyImportService::defaultLegacyPath())));
    if (progress_->maximum() == 0) progress_->setRange(0, 1);
    status_->setPlainText(QString::fromStdString(pb::summarize(r)));
    emit busy(false);
    emit libraryChanged();
}

void LibraryTab::onSupersede() {
    const pb::SupersedeService svc;
    const auto pairs = svc.findAllPairs(ctx_.tracks);
    if (pairs.empty()) {
        QMessageBox::information(this, "Remplacement", QString::fromUtf8("Aucun remplacement possible."));
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle("Confirmer le remplacement");
    auto* v = new QVBoxLayout(&dlg);
    v->addWidget(new QLabel(QString::fromUtf8(
        "Cochez les paires à remplacer (ancienne → nouvelle). Les presets suivent la nouvelle piste ; "
        "l'ancienne est supprimée de la bibliothèque."), &dlg));
    auto* list = new QListWidget(&dlg);
    for (const auto& p : pairs) {
        auto* it = new QListWidgetItem(QString::fromStdString(p.oldLossy.path) + QString::fromUtf8(" → ")
                                       + QString::fromStdString(p.newLossless.path), list);
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(Qt::Unchecked);  // nothing checked by default
    }
    v->addWidget(list);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    box->button(QDialogButtonBox::Ok)->setText("Remplacer");
    box->button(QDialogButtonBox::Cancel)->setText("Annuler");
    v->addWidget(box);
    connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    dlg.resize(760, 420);
    if (dlg.exec() != QDialog::Accepted) return;

    int applied = 0;
    QStringList errors;
    for (int i = 0; i < list->count(); ++i) {
        if (list->item(i)->checkState() != Qt::Checked) continue;
        const auto& p = pairs[static_cast<size_t>(i)];
        try {
            svc.apply(p.oldLossy.id, p.newLossless.id, ctx_.tracks, ctx_.presets);
            ++applied;
        } catch (const std::exception& e) {
            errors << QString::fromStdString(p.oldLossy.path + ": " + e.what());
        }
    }
    status_->setPlainText(QString::fromUtf8("%1 remplacement(s) appliqué(s).").arg(applied)
                     + (errors.isEmpty() ? QString() : QString::fromUtf8(" Erreurs : ") + errors.join("; ")));
    if (applied > 0) emit libraryChanged();
}

} // namespace gui
