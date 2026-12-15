#pragma once

#include <QDialog>
#include <memory>
#include <string>

QT_BEGIN_NAMESPACE
class QTabWidget;
QT_END_NAMESPACE

namespace gui {

class PresetBuilderCtx;
class IngestTab;
class BrowseTab;
class CreatePresetTab;
class ManagePresetsTab;
class LibraryTab;
class TransportWidget;

class PresetBuilderDialog : public QDialog {
    Q_OBJECT
public:
    explicit PresetBuilderDialog(const std::string& executableDir,
                                 QWidget* parent = nullptr);
    ~PresetBuilderDialog() override;

    void done(int result) override;  // stops workers before the dialog is hidden

signals:
    // Emitted when a preset is exported to the Spellbound user presets dir so
    // PresetSelector can refresh.
    void presetExported();

protected:
    void closeEvent(QCloseEvent* e) override;

private slots:
    void onIngesting(bool active);
    void onLibraryBusy(bool active);

private:
    void buildUi();
    void setWorkerBusy(QWidget* owner, bool active);
    void stopWorkers();
    void onPresetExported();

    std::string              execDir_;
    std::unique_ptr<PresetBuilderCtx> ctx_;

    QTabWidget*       tabs_       = nullptr;
    IngestTab*        ingestTab_  = nullptr;
    BrowseTab*        browseTab_  = nullptr;
    CreatePresetTab*  createTab_  = nullptr;
    ManagePresetsTab* manageTab_  = nullptr;
    LibraryTab*       libraryTab_ = nullptr;
    TransportWidget*  transport_  = nullptr;
};

} // namespace gui
