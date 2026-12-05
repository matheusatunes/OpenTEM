#pragma once
#include <map>
#include <functional>
#include <QJsonObject>
#include "core/ImageData.h"
#include "core/SpectrumImage.h"
#include "io/Export.h"
#include "io/Figure.h"
#include "core/EdsQuant.h"
#include <QColor>
#include <QFutureWatcher>
#include <QLineF>
#include <QTimer>
#include <QWidget>
#include <set>

class ImageView;
class XYPlot;
class QListWidget;
class QListWidgetItem;
class QTableWidget;
class QSpinBox;
class QDoubleSpinBox;
class QButtonGroup;
class QCheckBox;
class QLabel;
class QPushButton;
class QSplitter;

// EDX spectrum-image workspace: element colour mix, image browser, area
// spectrum with line markers, quantification and composition profiles.
class SpectrumImageTab : public QWidget {
    Q_OBJECT
public:
    enum Mode { Counts = 0, Net = 1, WtPct = 2, AtPct = 3 };
    SpectrumImageTab(EdsPtr eds, QList<ImagePtr> references, const QStringList& initialElements, const QString& source, QWidget* parent = nullptr);

    ImageView* view() const { return m_view; }
    ImageView* view2() const { return m_view2; }  // right panel of the split (one map at full size)
    void setSplit(bool on);
    void showRight(int tile);
    QString title() const { return "ColorMix (EDX)"; }
    void setLetter(const QString& l) { m_letter = l; }
    QString letter() const { return m_letter; }

    // Currently selected tile (for the Display Settings panel)
    ImagePtr selectedImage() const;
    DisplayParams selectedDisplay() const;
    void setSelectedDisplay(const DisplayParams& d);
    QList<QPair<QString, QString>> properties() const;

    std::set<int> elements() const;
    void setElement(int z, bool on);
    // X-ray line for an element's map and quantification ("La", …); empty = automatic main line
    void setElementLine(int z, const QString& line);
    std::map<int, QString> elementLines() const;  // only elements not on their automatic line
    double spectrumMaxKeV() const;
    void clearElements();
    void autoIdentify();

    void exportMenu();
    QList<Figure::Panel> figurePanels() const;   // colour mix + element maps
    QList<ImagePtr> rawImages() const;            // element maps (current mode)
    SpectrumPtr currentSpectrum() const;          // area or whole-map spectrum
    QList<Figure::SpectrumMarker> markers() const;
    const EdsQuant::Settings& quantSettings() const { return m_qs; }
    const EdsQuant::Settings& quantDefaults() const { return m_qsDefault; }
    void setQuantSettings(const EdsQuant::Settings& s);
    // EDX settings presets (elements, lines, colours, mix, map quantity, filters, quantification model)
    QJsonObject presetSettings() const;
    void applyPreset(const QJsonObject& o);

signals:
    void selectionChanged();
    void elementsChanged();
    void openAsImage(ImagePtr img, int colormap);
    void status(const QString& msg);

private:
    // element-map colours from a palette (Palettes::…); empty = default colours
    QString m_palette;
    class QToolButton* m_paletteBtn = nullptr;
    void paletteMenu();
    void applyPalette(const QString& key, bool remember);
    void recolorElements();
    struct Tile {
        bool isElement = false;
        int z = 0;
        QString line;         // e.g. "Ka"
        double energy = 0;    // keV
        QColor color;
        ImagePtr raw;         // counts (after pre-filter)
        ImagePtr shown;       // in the current mode
        DisplayParams disp;
        bool inMix = false;
        bool levelsSet = false;
        DisplayParams modeDisp[4];             // levels last used in each mode (Counts, Net, wt%, at%)
        bool modeSet[4] = {false, false, false, false};
        double bgFraction = 0;
        double sensitivity = 0;
    };
    void buildUi();
    void scheduleMaps();
    void computeMaps();
    void applyMode();
    void refreshTiles();
    void renderMix();
    void updateSpectrumPlot();
    void computeAreaSpectrum();
    void updateQuantTable();
    void updateProfile();
    void selectTile(int idx);
    double windowWidth(double e) const;
    struct NetResult { double gross, bg, net, sigma; };
    NetResult netCounts(const std::vector<double>& spec, double e) const;
    int tileOf(QListWidgetItem* it) const;
    QString modeUnit() const;

    EdsPtr m_eds;
    QString m_source, m_letter;
    std::vector<Tile> m_tiles;  // references first, then elements (sorted by Z)
    int m_sel = -1;
    Mode m_mode = Counts;
    std::vector<double> m_sum, m_area;
    QRect m_areaRoi;

    ImageView* m_view;
    ImageView* m_view2 = nullptr;
    QWidget* m_panel2 = nullptr;
    class QComboBox* m_rightCombo = nullptr;
    QPushButton* m_splitBtn = nullptr;
    QSplitter* m_viewSplit = nullptr;
    int m_right = -1;  // tile shown on the right (−1: another tab, m_rightExt)
    struct ExtPick { QString title; std::function<ImagePtr()> image; std::function<DisplayParams()> display; } m_rightExt;
    void showRightExt(int k);
    void updateRight();
    QString tileName(int i) const;
    QListWidget* m_browser;
    XYPlot* m_spec;
    XYPlot* m_profile;
    QTableWidget* m_quant;
    QSpinBox* m_f0;
    QSpinBox* m_f1;
    QDoubleSpinBox* m_sigma;
    QDoubleSpinBox* m_window;
    QDoubleSpinBox* m_e0;
    QSpinBox* m_profWidth;
    QCheckBox* m_logSpec;
    QButtonGroup* m_modeGroup;
    QLabel* m_busy;
    QLabel* m_quantNote;

    QTimer m_mapTimer, m_areaTimer;
    struct MapResult { std::vector<std::vector<float>> maps; std::vector<double> sum; int f0, f1; };
    QFutureWatcher<MapResult> m_mapWatcher;
    QFutureWatcher<std::vector<double>> m_areaWatcher;
    bool m_mapPending = false, m_areaPending = false;
    std::vector<int> m_mapOrder;  // tile index for each computed map
    EdsQuant::Settings m_qs, m_qsDefault;
    EdsQuant::Output m_qWhole;      // quantification of the whole-map spectrum
    void quantWhole();
    QImage m_lastMix;
    QList<QPair<QString, QColor>> m_lastLegend;
};
