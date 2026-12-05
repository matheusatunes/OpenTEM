#pragma once
#include "core/Eels.h"
#include "io/Export.h"
#include "ui/ExtSources.h"
#include <QWidget>
#include <map>

class ImageView;
class XYPlot;
class QComboBox;
class QLabel;
class QCheckBox;
class QDoubleSpinBox;
class QLineEdit;
class QPushButton;
class QTableWidget;
class QRadioButton;

// EELS workspace: spectrum images (dual EELS: low loss + high loss of the same scan) or single spectra.
//  map  : survey / result maps (click a pixel or drag a region → its spectrum)
//  plot : the spectrum in eV, edge markers, background / signal windows, fitted background, SSD overlay
//  tools: ZLP alignment, thickness (t/λ and t with the mean free path of an element, alloy or compound),
//         Fourier-log / Fourier-ratio deconvolution, edge maps (power-law background) and jump ratios.
class EelsTab : public QWidget {
    Q_OBJECT
public:
    EelsTab(QList<Eels::DataPtr> data, const QString& source, QWidget* parent = nullptr);
    QString title() const { return "EELS analysis"; }
    QList<ImageView*> views() const;
    ImagePtr selectedImage() const;
    DisplayParams selectedDisplay() const;
    void setSelectedDisplay(const DisplayParams& d);
    QList<QPair<QString, QString>> properties() const;
    bool isSpectrumImage() const { return m_si; }

    // actions (buttons; also used by the off-screen test)
    void alignZlp();
    void undoAlignment();
    void computeThickness();
    void runFourierLogSI();
    void runFourierRatioSI();
    void computeEdgeMaps();
    void addElements(const QString& symbols);  // "Ti O Al": their edges in the high-loss range
    void setMaterial(const QString& compositionText, double density, bool iakoubovskii);
    void showMap(const QString& name);
    void setSplit(bool on);                    // two maps side by side (own map lists, zoom/pan and selection shared)
    void showMap2(const QString& name);
    bool isSplit() const { return m_split; }
    void setSpectrumItem(int i);
    void selectPixel(int x, int y);
    void selectRegion(const QRect& r);  // null = whole scan
    void selectEdgeRow(int row);
    int findEdgesAuto();      // search the spectrum shown (pixel / region / whole scan); returns the number of rises
    int addFoundEdges();      // add the elements of the ticked results; returns how many were added
    QStringList foundSummary() const;
    void setShowSsd(bool on);
    QStringList mapNames() const;
    QString thicknessSummary() const;
    QString edgeSummary() const;

signals:
    void selectionChanged();  // the shown map changed (Display Settings / properties follow)
    void cursorInfo(const QString& text);
    void openImageRequested(ImagePtr img);  // "Open map as image tab"

private:
    struct Item {  // one entry of the spectrum selector
        QString label;
        Eels::DataPtr d;
    };
    struct Map {
        ImagePtr img;
        DisplayParams disp;
    };
    QWidget* buildControls();
    void rebuildItems();
    void addMap(const QString& name, ImagePtr img, int colormap, bool show = true, bool symmetric = false);
    void refreshPlot(bool resetView = false);
    void refreshMaterial();
    void refreshEdgeMarkers();
    void refreshZlpInfo();
    void zoomToEdge();
    void defaultRange();
    Eels::Microscope microscope() const;
    double lambdaNm(QString* how = nullptr) const;
    Eels::EdgeWindows rowWindows(int row) const;
    Eels::Edge rowEdge(int row) const;
    void addEdgeRow(const Eels::Edge& e);
    std::vector<double> currentSpectrum(const Eels::Data& d) const;
    Eels::DataPtr ll() const { return m_ll; }
    Eels::DataPtr hl() const { return m_hl; }

    QString m_source;
    bool m_si = false;
    Eels::DataPtr m_llOrig, m_hlOrig, m_ll, m_hl, m_llDec, m_hlDec;
    QList<Eels::DataPtr> m_extra;  // other single spectra in the file
    std::vector<Item> m_items;
    std::vector<float> m_zlpBefore;  // ZLP map before alignment (undo + statistics)
    bool m_aligned = false;
    std::map<QString, Map> m_maps;
    QStringList m_mapOrder;
    QString m_mapShown, m_mapShown2;
    bool m_split = false;
    int m_active = 0;  // panel whose map Display Settings edit (0 left, 1 right)
    QPoint m_px{-1, -1};
    QRect m_roi;
    std::vector<Eels::Edge> m_edges;  // rows of the edge table
    std::vector<Eels::EdgeCandidate> m_cands;  // automatic search results (rows of m_found)
    QTableWidget* m_found = nullptr;
    QDoubleSpinBox* m_sens = nullptr;
    QLabel* m_foundInfo = nullptr;
    QString m_thickSummary, m_edgeSummary;

    ImageView* m_view = nullptr;
    ImageView* m_view2 = nullptr;
    QWidget* m_panel2 = nullptr;
    class QSplitter* m_mapSplit = nullptr;
    QComboBox* m_mapCombo2 = nullptr;
    QList<ExtSource> m_ext;  // other tabs offered on the right
    void fillMapCombo2();
    QPushButton* m_splitBtn = nullptr;
    XYPlot* m_plot = nullptr;
    QComboBox *m_mapCombo = nullptr, *m_itemCombo = nullptr, *m_material = nullptr, *m_units = nullptr, *m_method = nullptr, *m_bgMethod = nullptr;
    QLabel *m_selLabel = nullptr, *m_zlpInfo = nullptr, *m_compInfo = nullptr, *m_lambdaInfo = nullptr, *m_thickInfo = nullptr,
           *m_decInfo = nullptr, *m_edgeInfo = nullptr, *m_nearInfo = nullptr, *m_dataInfo = nullptr;
    QDoubleSpinBox *m_e0 = nullptr, *m_alpha = nullptr, *m_beta = nullptr, *m_density = nullptr;
    QLineEdit *m_comp = nullptr, *m_elements = nullptr;
    QCheckBox *m_logY = nullptr, *m_showSsd = nullptr, *m_showBg = nullptr, *m_subtract = nullptr, *m_angCorr = nullptr,
              *m_useRatio = nullptr, *m_allEdges = nullptr;
    QPushButton *m_alignBtn = nullptr, *m_undoBtn = nullptr;
    QRadioButton *m_pickPixel = nullptr, *m_pickRegion = nullptr;
    QTableWidget* m_table = nullptr;
    bool m_block = false;
};
