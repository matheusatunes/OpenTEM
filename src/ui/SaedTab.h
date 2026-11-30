#pragma once
#include "core/Crystal.h"
#include "core/Saed.h"
#include "core/ImageData.h"
#include "core/Processing.h"
#include "io/Export.h"
#include <QPointer>
#include <functional>
#include <QWidget>

class ImageView;
class StatusLight;
class XYPlot;
class QLabel;
class QCheckBox;
class QDoubleSpinBox;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTableWidget;
class QTabWidget;
class QNetworkAccessManager;
class QNetworkReply;
class QJsonArray;

// Crystallographic indexing of a selected-area electron diffraction pattern:
// single-crystal spot patterns (zone axis) and Debye–Scherrer ring patterns
// (nanocrystalline), against phases loaded from CIF files or searched in the
// Crystallography Open Database (COD).
class SaedTab : public QWidget {
    Q_OBJECT
public:
    SaedTab(ImagePtr pattern, QWidget* parent = nullptr);
    QString title() const { return "SAED indexing"; }
    ImageView* view() const { return m_view; }
    QList<ImageView*> views() const;
    ImagePtr selectedImage() const { return m_img; }
    DisplayParams selectedDisplay() const { return m_disp; }
    void setSelectedDisplay(const DisplayParams& d);
    QList<QPair<QString, QString>> properties() const;
    // The pattern with the current overlay (labels, simulated spots, rings, scale bar), ≤ maxWidth px wide.
    QImage renderLabelled(int maxWidth = 2048) const;
    bool loadCifFile(const QString& path, QString* err = nullptr);
    // One click: detect spots, then index them against the ticked phases.
    void autoIndex(bool calibrationUnknown);
    // scripted use (tests, figure making): set without touching the saved settings
    void setCorrection(double factor) { setCalibration(factor, "manual"); }
    // Elements from the EDX analysis of the same experiment (for "From EDX" in the phase finder).
    void setElementSuggestion(std::function<QStringList()> f);
    void setLabelSize(int px);
    // scripted use: label mode / info size, and ring detection + indexing in one go
    void setLabelMode(int mode);
    void setInfoSize(int px);
    void detectAndIndexRings();
    // Crop the pattern to the rectangle drawn on it (R); centre, phases and calibration are kept.
    void cropToSelection();
    void undoCrop();
signals:
    void selectionChanged();
    void indexStatusChanged(int state);  // StatusLight::State

private:
    struct Phase {
        Cryst::Crystal c;
        std::vector<Cryst::Reflection> refl;
        std::vector<Cryst::Family> fam;
        double gmax = 0;
        bool on = true;
        QColor color;
        Cryst::RingSolution rings;  // last ring indexing for this phase
    };
    enum Pick { PickNone, PickCentre, PickSpot, PickRing };

    void buildUi();
    QWidget* buildCalibration();
    QWidget* buildPhases();
    QWidget* buildSpots();
    QWidget* buildRings();

    double pxInvA() const;  // effective 1/Å per pixel (nominal × correction)
    // image pixel ↔ reciprocal vector (x right, y up, 1/Å), with the elliptical-distortion correction
    Cryst::V2 gOf(const QPointF& px) const;
    QPointF imgOf(double gx, double gy) const;
    double gLen(const QPointF& px) const { auto g = gOf(px); return std::hypot(g.x, g.y); }
    QString setupKey() const;
    QString setupLabel() const;
    void loadSavedCalibration();
    void setCalibration(double factor, const QString& note);
    void setCentre(QPointF c, const QString& how);
    void autoCentre();
    void setPick(Pick p);
    void onClicked(const QPointF& pos, Qt::KeyboardModifiers mods);

    void addPhase(Cryst::Crystal c, const QString& libKey = QString());
    void ensureReflections(Phase& p);
    double patternGmax() const;
    void refreshPhaseList();

    void detectSpots();
    void indexSpots();
    void refreshSpotTable();
    void refreshSolutionTable();

    void detectRings();
    void indexRings();
    void refreshRingTables();
    void updateProfilePlot();

    void codSearch();
    void codImport(const QString& id);
    void addFromLibrary(const QString& key);
    void fetchCod(const QString& id, std::function<void(bool ok)> done);  // download → library → candidates
    // ---- phase finder (unknown / multiphase) and packs: SaedPhaseFinder.cpp
    QWidget* buildFinder();
    std::vector<double> measuredG() const;  // ring radii, or distinct spot |g| (1/Å)
    void findPhases();
    void rankCandidates();
    void addCheckedAndIndex();
    void openPacks();
    bool hasPhase(const QString& source) const;
    void openLibrary();  // browse / search / manage the local CIF library
    void fillLibraryRows(const QString& query);  // library matches at the top of the search table
    void exportCsv();
    void updateOverlay();
    void status(const QString& s);
    void updateLight();  // green / amber / red indexing status

    ImagePtr m_img;
    ImagePtr m_uncropped;     // full pattern while a crop is active
    QPoint m_cropOffset;      // top-left of the crop in the full pattern
    QPushButton* m_undoCrop = nullptr;
    DisplayParams m_disp;
    ImageView* m_view = nullptr;
    double m_pxNominal = 0;  // 1/Å per px from metadata
    double m_cal = 1.0;      // calibration correction factor
    QPointF m_centre;
    QString m_centreHow;
    Pick m_pick = PickNone;

    std::vector<Phase> m_phases;
    std::vector<QPointF> m_spots;  // image px
    std::vector<Cryst::SpotSolution> m_sols;
    int m_selSol = -1;
    std::vector<double> m_ringsPx;
    std::vector<std::pair<double, double>> m_profile;  // radius px, mean
    int m_ringPhase = -1;
    // multi-phase rings / multi-grain spots
    Cryst::MultiRingResult m_multi;
    bool m_multiActive = false;
    std::vector<Cryst::SpotSolution> m_grains;  // spotHkl over all spots; one entry per grain
    QCheckBox* m_multiPhase = nullptr;
    QCheckBox* m_multiGrain = nullptr;

    // widgets
    QLabel* m_calLabel = nullptr;
    QDoubleSpinBox* m_calSpin = nullptr;
    QDoubleSpinBox* m_manualPx = nullptr;
    QLabel* m_centreLabel = nullptr;
    QPushButton* m_pickCentreBtn = nullptr;
    QListWidget* m_phaseList = nullptr;
    QLineEdit* m_codQuery = nullptr;
    QTableWidget* m_codTable = nullptr;
    QPushButton* m_codImport = nullptr;
    QPushButton* m_codGo = nullptr;     // Search / Cancel
    class QTimer* m_codTick = nullptr; // elapsed-time display while COD answers
    qint64 m_codStart = 0;
    QLabel* m_codStatus = nullptr;
    QTabWidget* m_mode = nullptr;
    QPushButton* m_pickSpotBtn = nullptr;
    QTableWidget* m_spotTable = nullptr;
    QDoubleSpinBox *m_lenTol = nullptr, *m_angTol = nullptr, *m_calTol = nullptr;
    QCheckBox* m_unknownCal = nullptr;
    QTableWidget* m_solTable = nullptr;
    QCheckBox* m_showSim = nullptr;
    QCheckBox* m_showInfo = nullptr;  // info box: phase, lattice parameters, zone axis / rings, fit
    class QComboBox* m_labelMode = nullptr;  // see LabelMode
    class QSpinBox* m_labelSize = nullptr;
    class QSpinBox* m_infoSize = nullptr;  // info box text size (independent of the labels)
    enum LabelMode { LabelIndexed = 0, LabelIndexedD, LabelAllSim, LabelNumbers, LabelNone };
    QPushButton* m_pickRingBtn = nullptr;
    XYPlot* m_profPlot = nullptr;
    QTableWidget* m_ringTable = nullptr;
    QDoubleSpinBox *m_ringTol = nullptr, *m_ringCalTol = nullptr;
    QCheckBox* m_ringUnknownCal = nullptr;
    Saed::Distortion m_dist;  // elliptical distortion (projector lens); identity unless fitted
    QCheckBox* m_ellipseOn = nullptr;
    QLabel* m_ellipseLabel = nullptr;
    QDoubleSpinBox* m_ringSigma = nullptr;
    class QSpinBox* m_maxRings = nullptr;
    QCheckBox* m_profResidual = nullptr;
    std::vector<double> m_resid;  // background-subtracted profile (for the plot)
    QTableWidget* m_ringSolTable = nullptr;
    QCheckBox* m_showCalcRings = nullptr;  // indexed (calculated) rings
    QCheckBox* m_showDetRings = nullptr;   // detected (measured) rings
    QLabel* m_status = nullptr;
    StatusLight* m_light = nullptr;
    bool m_spotTried = false, m_ringTried = false;

    std::function<void(QPainter&, const QTransform&, const QRectF&)> m_overlayFn;  // last overlay (for export)
    // phase finder
    struct Cand {
        bool lib = false;
        QString ref;  // library key or COD ID
        QString name, formula, sg, source, method;
        double score = 0;
        int rings = 0;
    };
    std::vector<Cand> m_cands;
    QLineEdit* m_finderElems = nullptr;
    QCheckBox *m_finderLib = nullptr, *m_finderCod = nullptr;
    class QSpinBox *m_finderMaxEl = nullptr, *m_finderTop = nullptr;
    QPushButton *m_finderGo = nullptr, *m_edxBtn = nullptr;
    QTableWidget* m_finderTable = nullptr;
    QLabel* m_finderStatus = nullptr;
    std::function<QStringList()> m_edxElements;
    QList<QPointer<QNetworkReply>> m_finderReplies;
    QJsonArray* m_codPool = nullptr;
    int m_finderPending = 0;
    QNetworkAccessManager* m_net = nullptr;
    QPointer<QNetworkReply> m_codReply;
};
