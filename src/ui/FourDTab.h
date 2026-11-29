#pragma once
// 4D-STEM / SPED workspace: virtual bright / annular / dark-field imaging with a live detector,
// Bragg-peak finding, lattice fitting + strain maps, and phase / orientation maps by template matching
// against CIF phases (library, packs or files).
#include "core/FourD.h"
#include "core/FourDAcom.h"
#include "io/Export.h"
#include "io/Figure.h"
#include <QFutureWatcher>
#include <QTimer>
#include <QWidget>
#include <functional>
#include <memory>

class ImageView;
class QLabel;
class QComboBox;
class QSpinBox;
class QDoubleSpinBox;
class QCheckBox;
class QPushButton;
class QProgressBar;
class QListWidget;
class QRadioButton;
class QGroupBox;

class FourDTab : public QWidget {
    Q_OBJECT
public:
    explicit FourDTab(std::shared_ptr<FourD::Dataset> ds, QWidget* parent = nullptr);
    ~FourDTab() override;
    QString title() const { return "4D-STEM"; }
    QList<ImageView*> views() const;
    void fixSyncGroups();  // after MainWindow::wireView: map panels zoom together, the pattern view on its own
    ImagePtr selectedImage() const;
    DisplayParams selectedDisplay() const;
    void setSelectedDisplay(const DisplayParams& d);
    QList<QPair<QString, QString>> properties() const;
    QList<Figure::Panel> figurePanels() const;
    QList<ImagePtr> rawImages() const;

    // ---- scripted use (off-screen tests): run steps synchronously
    bool busy() const { return m_busy; }
    void waitIdle();
    void testRunAll(const QStringList& cifs);
    void testSaveViews(const QString& prefix);
    QStringList mapNames() const;
    void showMap(const QString& name);
    void selectPosition(int x, int y);
    void testRegion(const QRect& r);
    void testPanels(int n, const QString& png);  // n map panels, rendered side by side into one PNG  // region-only strain + phases, peaks found only in the region

signals:
    void selectionChanged();
    void cursorInfo(const QString& text);  // from any of the views

private:
    enum DetMode { DetBF = 0, DetADF = 1, DetDF = 2 };
    enum DpShow { ShowMean = 0, ShowMax = 1, ShowSelected = 2, ShowRegion = 3 };
    enum DpClick { ClickDetector, ClickG1, ClickG2 };
    enum MapKind { Gray, Diverging, Rgb };
public:
    struct LegendRow {
        QString label;
        QColor color;
        double pct = 0;
        bool hollow = false;  // "not indexed"
    };
private:
    struct Map {
        QString name;
        ImagePtr img;
        DisplayParams disp;
        MapKind kind = Gray;
        QImage rgb;
        QList<QPair<QString, QColor>> chips;
        QString unit;
        QString detail;  // shown after the name (e.g. which spot a dark-field image uses)
        std::vector<LegendRow> rows;  // phase legend (phase map)
        QRect roi;                    // analysed region (empty = whole scan): outside is dimmed
        int legendPhase = -1;  // IPF legend for this phase
    };
    struct PhaseDef {
        Acom::Phase phase;     // phase.name = display label (editable)
        QString key;           // library key or file path
        QString autoLabel;     // label from the pack / formula (Reset)
        QString subtitle;      // space group · cell · source
        bool checked = true;
        bool matrix = false;   // matrix phase: precipitates are searched in the spots left after removing its pattern
    };

    void buildUi();
    QWidget* buildDatasetBox();
    QWidget* buildDetectorBox();
    QWidget* buildPeaksBox();
    QWidget* buildStrainBox();
    QWidget* buildPhaseBox();
    QWidget* buildExportBox();

    void runJob(const QString& what, std::function<void(FourD::Job&)> work, std::function<void()> done);
    void setBusy(bool b);
    void startStats();
    void onStatsReady();
    void applyLayout(int w, int h, int stride);

    // virtual detector
    std::vector<FourD::Shape> shapes() const;
    void detectorChanged();
    void requestVirtual();
    void syncDetectorSpins();
    void virtualName(QString* name, QString* detail) const;  // from where the detector actually is

    // diffraction view
    void refreshDp();
    void updateDpOverlay();
    void onDpClicked(const QPointF& p, Qt::KeyboardModifiers mods);
    std::vector<float> currentPattern(int* nAveraged) const;
    FourD::PeakParams peakParams(double countScale) const;
    void refreshMeanPeaks();

    // real-space view / maps
    void setMap(const Map& m, bool select = false);
    void refreshMapCombo();
    void showCurrentMap();
    void updateRealOverlay();
    void updateInfo();
    ImagePtr makeMapImage(const std::vector<float>& v, const QString& title) const;
    Map grayMap(const QString& name, const std::vector<float>& v, const QString& unit = QString(), double lo = 0.5, double hi = 99.5) const;
    Map divergingMap(const QString& name, const std::vector<float>& v, const std::vector<uint8_t>& valid, double range, const QString& unit) const;

    // analysis steps
    void findAllPeaks();
    void autoLattice();
    void computeStrain();
    void updateStrainMaps();
    void updateLatticeLabel();
    void addFromLibrary();
    void addPack();
    void addCifFile();
    bool addPhase(const Cryst::Crystal& c, const QString& key, const QString& label = QString());
    void applyPhaseMeta(int i);  // label / colour changed: lists, bank, maps, overlays
    void phaseMenu(const QPoint& pos);
    void editZones(int row);
    void duplicatePhase(int row);          // second entry of the same CIF (own label, colour, zones)               // allowed zone axes of a phase (orientation relationship)
    void phasePaletteMenu();
    void applyPhasePalette(const QString& key, bool remember);
    QString bankSignature() const;         // ticked phases + zones + bank parameters (bank reuse)
    void applyCleanup();                   // m_matches = m_matchesRaw, optionally 3 × 3 majority-filtered
    void refreshPhaseList();
    std::vector<Acom::Phase> checkedPhases() const;
    Acom::BankParams bankParams() const;
    Acom::MatchParams matchParams() const;
    void indexMeanPattern();
    void computePhases();
    void buildPhaseMaps();
    void saveCurrentMap();
    void saveAllMaps();
public:
    bool saveAllMapsTo(const QString& dir, const QString& base, QString* err = nullptr) const;
private:
    QImage renderMap(const Map& m) const;
    void findAllPeaksThen(std::function<void()> then);
    std::vector<uint8_t> analysisMask(QRect* roi) const;  // region-only analysis: mask of the drawn region, else empty
    bool peaksCover(const std::vector<uint8_t>& mask) const;
    bool checkRegion();

    std::shared_ptr<FourD::Dataset> m_ds;
    FourD::Stats m_st;
    bool m_hasStats = false;
    std::vector<uint8_t> m_dropout;
    double m_dropFrac = 0;
    int m_repeatedW = 0;

    // detector
    std::vector<FourD::Shape> m_dfSpots;  // dark-field disks
    int m_vGen = 0;
    bool m_vRunning = false, m_vPending = false;
    std::shared_ptr<FourD::Job> m_vJob;
    QTimer m_vTimer;
    std::vector<float> m_vimg;
    std::shared_ptr<std::vector<float>> m_vOut;
    std::vector<float> m_regionMean;
    int m_regionN = 0;

    // peaks / lattice / strain
    FourD::PeakList m_peaks;
    std::vector<uint8_t> m_peakMask;  // positions with peaks (empty = all)
    QRect m_strainRoi, m_phaseRoi;
    std::vector<FourD::Peak> m_meanPeaks;
    FourD::Lattice m_ref;
    std::vector<FourD::LatticeFit> m_fits;
    FourD::Lattice m_refUsed;
    FourD::StrainMaps m_strain;

    // phases
    std::vector<PhaseDef> m_phases;
    std::shared_ptr<Acom::Bank> m_bank;
    QString m_bankSig;
    std::vector<Acom::Match> m_matches;     // shown (after the optional clean-up)
    std::vector<Acom::Match> m_matchesRaw;  // as matched
    QString m_phasePalette;                 // palette key for phase colours (empty = OpenTEM default)
    double m_matchCal = 0;
    Acom::Match m_meanMatch;
    bool m_showMeanMatch = false;

    // maps
    std::vector<Map> m_maps;
    int m_mapIdx = 0;
    int m_selX = -1, m_selY = -1;
    QRect m_region;
    bool m_focusDp = false;
    ImagePtr m_dpImg;
    DisplayParams m_dpDisp;
    bool m_dpUserLevels = false;  // the user set the pattern levels: keep them
    std::vector<FourD::Peak> m_dpPeaks;  // peaks of the shown pattern
    DpClick m_click = ClickDetector;

    // jobs
    bool m_busy = false;
    std::shared_ptr<FourD::Job> m_job;
    QFutureWatcher<void>* m_watch = nullptr;
    QFutureWatcher<void>* m_vWatch = nullptr;
    std::function<void()> m_jobDone;
    QTimer m_progTimer;
    std::function<void(QPainter&, const QTransform&, const QRectF&)> m_dpOv, m_realOv;

    // widgets
    ImageView* m_real = nullptr;  // the active map panel's view
    struct Panel {
        QWidget* box = nullptr;
        QComboBox* combo = nullptr;
        QLabel* detail = nullptr;
        ImageView* view = nullptr;
        int map = -1;
        std::function<void(QPainter&, const QTransform&, const QRectF&)> overlay;
    };
    static constexpr int kMaxPanels = 6;
    Panel m_panels[kMaxPanels];
    int m_active = 0, m_nPanels = 1;
    QComboBox* m_layoutCombo = nullptr;
    class QGridLayout* m_grid = nullptr;
    QObject* m_mapSync = nullptr;
    void setPanelCount(int n);
    QTimer m_panelTimer;  // deferred panel-count change (after the combo popup has closed)
    int m_pendingPanels = 1;
    void renderPanel(int i);
    void setActivePanel(int i);
    void panelOverlay(int i);
    ImageView* m_dp = nullptr;
    QComboBox* m_dpShow = nullptr;
    QLabel* m_dpTitle = nullptr;
    QLabel* m_info = nullptr;
    QCheckBox* m_regionTool = nullptr;
    QCheckBox* m_regionOnly = nullptr;
    QCheckBox* m_ovDetector = nullptr;
    QCheckBox* m_ovPeaks = nullptr;
    QCheckBox* m_ovLattice = nullptr;
    QCheckBox* m_ovSim = nullptr;

    QLabel* m_dsInfo = nullptr;
    QLabel* m_layoutNote = nullptr;
    QSpinBox* m_layW = nullptr;
    QSpinBox* m_layH = nullptr;
    QSpinBox* m_layS = nullptr;
    QDoubleSpinBox* m_cal = nullptr;

    QComboBox* m_detMode = nullptr;
    QDoubleSpinBox* m_detX = nullptr;
    QDoubleSpinBox* m_detY = nullptr;
    QDoubleSpinBox* m_detRin = nullptr;
    QDoubleSpinBox* m_detRout = nullptr;
    QLabel* m_detHint = nullptr;
    QCheckBox* m_fixDrop = nullptr;
    QCheckBox* m_fastMatch = nullptr;
    QCheckBox* m_cleanMap = nullptr;
    QPushButton* m_paletteBtn = nullptr;
    bool m_syncing = false;

    QDoubleSpinBox* m_pkThr = nullptr;
    QSpinBox* m_pkSep = nullptr;
    QSpinBox* m_pkMax = nullptr;
    QDoubleSpinBox* m_pkSigma = nullptr;
    QLabel* m_pkInfo = nullptr;

    QLabel* m_latInfo = nullptr;
    QRadioButton* m_refWhole = nullptr;
    QRadioButton* m_refRegion = nullptr;
    QCheckBox* m_axisG1 = nullptr;
    QDoubleSpinBox* m_axisDeg = nullptr;
    QDoubleSpinBox* m_strainRange = nullptr;
    QDoubleSpinBox* m_rotRange = nullptr;
    QDoubleSpinBox* m_fitTol = nullptr;
    QLabel* m_strainInfo = nullptr;

    QListWidget* m_phaseList = nullptr;
    QDoubleSpinBox* m_tplStep = nullptr;
    QDoubleSpinBox* m_gmax = nullptr;
    QDoubleSpinBox* m_tolRel = nullptr;
    QDoubleSpinBox* m_calRange = nullptr;
    QDoubleSpinBox* m_minScore = nullptr;
    QLabel* m_phaseInfo = nullptr;

    QProgressBar* m_progress = nullptr;
    QPushButton* m_cancel = nullptr;
    QLabel* m_jobLabel = nullptr;
    QList<QWidget*> m_jobWidgets;  // disabled while a job runs
};
