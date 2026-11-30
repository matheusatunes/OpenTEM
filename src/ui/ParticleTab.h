#pragma once
#include "core/ImageData.h"
#include "core/Particles.h"
#include "io/Export.h"
#include <QFutureWatcher>
#include <QJsonObject>
#include <QLineF>
#include <QPolygonF>
#include <QTimer>
#include <QWidget>

class ImageView;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFontComboBox;
class QGroupBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QSlider;
class QSpinBox;
class QTableWidget;

// Size histogram drawn in a fixed 640 × 480 "figure" coordinate system (6.4 × 4.8 in at 100 dpi),
// so the screen, PNG (300 dpi), SVG and PDF all look the same.
class ParticleHist : public QWidget {
    Q_OBJECT
public:
    struct Style {
        QString font = "Roboto Condensed";
        double size = 14, lineWidth = 1.8;
        bool bold = true;
    };
    struct Data {
        std::vector<double> d;       // values in display units
        QString xLabel, unit;
        int binMode = 0;             // 0 auto (Freedman–Diaconis), 1 number of bins, 2 bin width
        double binValue = 20;
        bool percent = false, logX = false, fit = true, lines = true, statsBox = true;
        double lnMu = 0, lnSigma = 0;  // log-normal fit in display units
        bool haveFit = false;
        QStringList stats;
        QString empty = "Press Run detection";
    };
    explicit ParticleHist(QWidget* parent = nullptr);
    void setData(Data d) { m_d = std::move(d); update(); }
    void setStyle(const Style& s) { m_s = s; update(); }
    const Style& style() const { return m_s; }
    void paintFigure(QPainter& p) const;  // into 640 × 480 logical units
    bool exportTo(const QString& path, QString* err) const;  // .png (300 dpi) / .svg / .pdf
    QSize sizeHint() const override { return {520, 390}; }
protected:
    void paintEvent(QPaintEvent*) override;
private:
    Data m_d;
    Style m_s;
};

// Bubble / void, precipitate and grain-size workspace (BubbleScope in OpenTEM).
// Opened only from Modules in the menu bar — never automatically.
class ParticleTab : public QWidget {
    Q_OBJECT
public:
    explicit ParticleTab(ImagePtr img, QWidget* parent = nullptr);
    ~ParticleTab() override;
    QString title() const { return "Particles: " + (m_img ? m_img->title : QString()); }
    ImageView* view() const { return m_view; }
    QList<ImageView*> views() const;
    ImagePtr selectedImage() const;
    DisplayParams selectedDisplay() const;
    void setSelectedDisplay(const DisplayParams& d);
    QList<QPair<QString, QString>> properties() const;

    // Any supported file → first image: .emd, .dm3/.dm4, or PNG / JPG / TIF / BMP (uncalibrated).
    static ImagePtr loadImageFile(const QString& path, QString* err);

    // scripted use (tests, batch)
    void setParams(const QJsonObject& o);
    QJsonObject params() const;
    void setRegion(const QRect& r, const QPolygonF& poly = {});
    void setScale(double nmPerPx);
    void runNow();  // synchronous detection + measurement
    int objectCount() const { return int(m_objs.size()); }
    QString summaryText() const;
    bool exportCsv(const QString& path, QString* err) const;
    bool exportSummary(const QString& path, QString* err) const;
    bool exportHistogram(const QString& path, QString* err) const;
    QImage renderAnnotated(int maxWidth = 0) const;
    double lastMs() const { return m_seg.ms; }
    void deleteAt(const QPointF& p);
    void addAt(const QPointF& centre, double radiusPx);
    void undo();
    // menu-bar controls (Modules › Particle analysis)
    void setShow(int i);
    int showIndex() const;
    void nudgeOffset(int dir);  // ± one arrow step on the active mode's threshold offset
    void resetOffset();
    void runDetection();

signals:
    void selectionChanged();
    void cursorInfo(const QString&);

private:
    enum Pick { PickNone, PickPoly, PickScale, PickDelete, PickAdd };
    void buildUi();
    QWidget* buildControls();
    QWidget* buildResults();
    void loadWidgets();       // params → widgets (mode switch, load settings)
    void readWidgets();       // widgets → params
    void modeChanged();
    void paramChanged();      // a detection parameter changed
    void startRun();
    void applySeg(Part::Seg s);
    void remeasure();
    void rebuildOutlines();
    void refreshDisplay();
    void refreshResults();
    void updateHint();
    void updateCalLabel();
    void setPick(Pick p);
    void onClick(const QPointF& pos, Qt::KeyboardModifiers mods);
    void finishPolygon();
    void rebuildMask();
    void saveSettings();
    void loadSettings();
    std::vector<double> sizes(QString* label = nullptr) const;  // nm, of the chosen size measure
    double unitFactor() const;   // nm → display unit
    QString unitName() const;
    double roiAreaNm2() const;
    void drawOverlay(QPainter& p, const QTransform& T, const QRectF& vis) const;

    ImagePtr m_img;
    std::shared_ptr<const std::vector<float>> m_pix;
    double m_nmPx = 1;
    QString m_calSource;
    Part::Params m_p;
    QRect m_rect;
    QPolygonF m_poly, m_polyDraft;
    std::vector<uint8_t> m_mask;
    double m_maskArea = 0;

    Part::Seg m_seg;
    std::vector<int32_t> m_lab;
    std::vector<Part::Obj> m_objs;
    Part::Summary m_sum;
    Part::PrecipReport m_prec;
    Part::Astm m_astm;
    bool m_tuning = false;      // a detection has been run: parameters now update live
    struct Edit { bool add; int id; std::vector<int> px; };
    std::vector<Edit> m_undo;
    int m_edits = 0;

    struct Outline { QRectF bb; std::vector<QLineF> lines; QColor color; };
    std::vector<Outline> m_outlines;
    std::vector<QPolygonF> m_testLines;

    Pick m_pick = PickNone;
    bool m_haveFirst = false;
    QPointF m_first;

    QFutureWatcher<Part::Seg> m_watch;
    bool m_pending = false;
    QTimer m_debounce;
    bool m_loading = false;

    ImagePtr m_sigImg, m_binImg;
    DisplayParams m_disp, m_dispSig, m_dispBin;
    int m_base = 0;

    ImageView* m_view = nullptr;
    QLabel* m_hint = nullptr;
    QLabel* m_banner = nullptr;
    QComboBox * m_mode = nullptr;
    QDoubleSpinBox * m_scale = nullptr;
    QLabel * m_calLbl = nullptr;
    QButtonGroup * m_tools = nullptr;
    QPushButton * m_polyBtn = nullptr;
    // blob detection
    QGroupBox * m_gDetect = nullptr;
    QComboBox * m_pol = nullptr;
    QDoubleSpinBox *m_sigBg = nullptr, *m_sigSm = nullptr, *m_pct = nullptr, *m_off = nullptr, *m_offStep = nullptr;
    QComboBox * m_thr = nullptr;
    QSlider * m_offSlider = nullptr;
    QSpinBox *m_close = nullptr, *m_open = nullptr, *m_splitDist = nullptr, *m_minArea = nullptr;
    QCheckBox *m_fill = nullptr, *m_split = nullptr, *m_border = nullptr;
    QLabel * m_minAreaLbl = nullptr;
    QGroupBox * m_gFilter = nullptr;
    QDoubleSpinBox *m_minD = nullptr, *m_maxD = nullptr, *m_minCirc = nullptr, *m_minSol = nullptr, *m_maxAsp = nullptr;
    QWidget *m_rowCirc = nullptr, *m_rowAsp = nullptr;
    QGroupBox * m_gPrecip = nullptr;
    QDoubleSpinBox * m_aspCut = nullptr;
    QComboBox * m_shape = nullptr;
    QCheckBox *m_thickCorr = nullptr, *m_colourClass = nullptr;
    // grains
    QGroupBox * m_gGrain = nullptr;
    QComboBox *m_gMethod = nullptr, *m_gPol = nullptr, *m_gThr = nullptr;
    QDoubleSpinBox *m_gSmooth = nullptr, *m_gPct = nullptr, *m_gOff = nullptr, *m_gOffStep = nullptr;
    QSlider * m_gOffSlider = nullptr;
    QSpinBox *m_gScale = nullptr, *m_gClose = nullptr, *m_gMinArea = nullptr;
    QCheckBox * m_gSkel = nullptr;
    QGroupBox * m_gAstm = nullptr;
    QComboBox * m_lines = nullptr;
    QSpinBox * m_nLines = nullptr;
    QCheckBox * m_showLines = nullptr;
    // common
    QDoubleSpinBox * m_thick = nullptr;
    QComboBox *m_show = nullptr, *m_sizeCol = nullptr, *m_unit = nullptr;
    QCheckBox *m_outline = nullptr, *m_live = nullptr;
    QPushButton * m_run = nullptr;
    QLabel * m_editLbl = nullptr;
    QDoubleSpinBox* m_qOff = nullptr;  // tuning bar above the image
    QSlider* m_qSlider = nullptr;
    QLabel* m_qOffLbl = nullptr;
    // results
    ParticleHist * m_hist = nullptr;
    QComboBox *m_bins = nullptr, *m_yMode = nullptr;
    QDoubleSpinBox * m_binVal = nullptr;
    QCheckBox *m_logX = nullptr, *m_fit = nullptr, *m_meanLines = nullptr, *m_statsBox = nullptr, *m_bold = nullptr;
    QFontComboBox * m_font = nullptr;
    QDoubleSpinBox *m_fontSize = nullptr, *m_lw = nullptr;
    QTableWidget * m_table = nullptr;
    QPlainTextEdit * m_summary = nullptr;
};
