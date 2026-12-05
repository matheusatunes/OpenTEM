#pragma once
#include "core/Eels.h"
#include "io/VeloxEmd.h"
#include <QFutureWatcher>
#include <QMainWindow>
#include <QIcon>
#include <QList>
#include <QMap>
#include <QRect>
#include <vector>
#include <memory>

class TileTabs;
class QProgressBar;
class QMenu;
namespace InSitu { class Movie; }
class QStackedWidget;
class QTreeWidget;
class QLabel;
class QActionGroup;
class QDockWidget;
class ExperimentsPanel;
class DisplayPanel;
class ProcessingPanel;
class ProfileView;
class SignalTab;
class ImageView;
class SpectrumImageTab;
class DpcTab;
class SaedTab;
struct ExportSource;
class PeriodicTable;
class Section;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;
    void openPath(const QString& path);  // file or folder

protected:
    void closeEvent(QCloseEvent* e) override;

private:
    struct Experiment {
        std::shared_ptr<VeloxEmd> emd;
        TileTabs* tabs = nullptr;
        int nextLetter = 0;
    };
    struct Loaded {
        std::unique_ptr<VeloxEmd> emd;
        bool dm = false;                 // Gatan DigitalMicrograph (.dm3 / .dm4): no VeloxEmd behind it
        int movieFrames = 0;             // a long image series (movie) → In situ workspace
        QList<SpectrumPtr> spectra;      // extra spectra (DM)
        QStringList notes;
        std::vector<std::pair<int, ImagePtr>> images;
        SpectrumPtr sum;
        EdsPtr eds;
        QStringList mapElements;
        QList<Eels::DataPtr> eels;       // EELS spectrum images / spectra (DM) → EELS workspace
        QString error;
    };

    void buildActions();
    void buildDocks();
    void openFile(const QString& path);
    void finishOpen();
    void showExperiment(const QString& path);
    void addTab(Experiment& ex, SignalTab* tab, bool activate);
    SignalTab* currentTab() const;
    SpectrumImageTab* currentSi() const;
    DpcTab* currentDpc() const;
    SaedTab* currentSaed() const;
    class ParticleTab* currentParticles() const;
    class EelsTab* currentEels() const;
    void addEelsTab(Experiment& ex, QList<Eels::DataPtr> data, const QString& source, bool activate);
    void openEftemDialog();
    void addParticleTab(Experiment& ex, ImagePtr img);
    void openParticleImage(const QString& path);  // PNG / JPG / TIF → particle workspace
    class InSituTab* currentInSitu() const;
    class FourDTab* currentFourD() const;
    void openFourD(const QString& path);  // 4D-STEM / SPED dataset (.blo, .mib, ARINA .h5)
    void addInSituTab(Experiment& ex, std::shared_ptr<InSitu::Movie> movie, bool activate);
    void openInSitu(const QString& path);  // movie file or DM frame folder
    void buildModulesMenu(QMenu* m);
    QProgressBar* m_loadBar = nullptr;
    void addSaedTab(Experiment& ex, ImagePtr img, bool activate);
    ExportSource buildExportSource();
    void openExportDialog();
    void openBatchExport();
    QList<ImageView*> allViews() const;
    void addSiTab(Experiment& ex, SpectrumImageTab* tab);
    Experiment* currentExperiment();
    void onCurrentTabChanged();
    void refreshProperties();
    void applyOp(const QString& opId);
    void imageArithmetic();
    void exportPng(bool withScaleBar);
    void exportTiff();
    void exportSpectrum();
    void copyView();
    void chooseFolder();
    void openFileDialog();
    void setTool(int t);
    void showShortcuts();
    void showProperties();
    void wireView(ImageView* v, TileTabs* group);
    void closeTab(TileTabs* tabs, int index);
    void closeExperiment(const QString& path);
    void about();

    QStackedWidget* m_stack;
    QWidget* m_welcome;
    QMap<QString, Experiment> m_experiments;  // by file path
    QString m_currentPath;
    QFutureWatcher<std::shared_ptr<Loaded>> m_loader;
    QString m_loadingPath;
    QStringList m_openQueue;  // files waiting for the loader

    ExperimentsPanel* m_expPanel;
    DisplayPanel* m_display;
    ProcessingPanel* m_procPanel;
    QTreeWidget* m_props;
    PeriodicTable* m_ptable;
    Section* m_ptableSection;
    class QuantPanel* m_quantPanel;
    Section* m_quantSection;
    ProfileView* m_profile;
    QDockWidget* m_profileDock;
    QLabel* m_cursorLabel;
    QLabel* m_fileLabel;
    QActionGroup* m_toolGroup;
    QAction* m_scaleBarAct;
    QList<QAction*> m_imageOnly;  // disabled for spectra
    QList<QAction*> m_moduleActs; // one per module, with its icon — also on the toolbar
    struct WindowLayout {
        QString name;
        QList<QRect> cells;  // QRect(column, row, columnSpan, rowSpan)
    };
    static const std::vector<WindowLayout>& windowLayouts();
    static QIcon layoutIcon(const QList<QRect>& cells);
    int m_layout = 0;  // index into windowLayouts(), applied to every experiment's tabs
    QDockWidget* m_expDock = nullptr;
    QDockWidget* m_settingsDock = nullptr;  // right panel: histogram / display, properties, periodic table, quant
    void resetPanels();
    // EDX menu: SI settings presets
    void buildEdsMenu(class QMenu* eds);
    void manageSiPresets();
    void applySiPreset(class SpectrumImageTab* si, const QString& name);
    bool m_profileParked = false;  // Line Profile dock hidden while on an EDX tab
    void setWindowLayout(int index);
    void homeZoom();
    QMetaObject::Connection m_tabConns[6];
    SignalTab* m_connectedTab = nullptr;
};
