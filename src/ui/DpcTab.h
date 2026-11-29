#pragma once
#include "core/Dpc.h"
#include "io/Export.h"
#include "io/Figure.h"
#include <QTimer>
#include <QWidget>

class ImageView;
class QLabel;
class QCheckBox;
class QComboBox;
class QSpinBox;
class QDoubleSpinBox;
class QSlider;
class QPushButton;
class QVBoxLayout;
class QGridLayout;
class QButtonGroup;

// Horizontal hue bar: shows the angle range and the segments; drag to set the active one.
class AngleBar : public QWidget {
    Q_OBJECT
public:
    explicit AngleBar(QWidget* parent = nullptr);
    void setRange(bool use360) { m_use360 = use360; update(); }
    void setSegments(const std::vector<Dpc::Segment>& s, int active) { m_segs = s; m_active = active; update(); }
    QSize sizeHint() const override { return {300, 46}; }
signals:
    void dragged(double lo, double hi);
    void released();
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
private:
    double xToAngle(double x) const;
    double angleToX(double a) const;
    bool m_use360 = false;
    std::vector<Dpc::Segment> m_segs;
    int m_active = 0;
    double m_dragStart = 0;
    bool m_dragging = false;
};

// DPC analysis workspace (port of DPC Viewer): magnitude, angle, combined and
// segmentation panels with arrows, colour wheel and phase segmentation.
class DpcTab : public QWidget {
    Q_OBJECT
public:
    DpcTab(ImagePtr complexImage, const QString& source, QWidget* parent = nullptr);
    QString title() const { return "DPC analysis"; }
    QList<ImageView*> views() const;
    ImagePtr selectedImage() const;
    DisplayParams selectedDisplay() const;
    void setSelectedDisplay(const DisplayParams& d);
    QList<QPair<QString, QString>> properties() const;
    // Visible panels as figure panels (vector arrows) for export.
    QList<Figure::Panel> figurePanels() const;
    QList<ImagePtr> rawImages() const;
signals:
    void selectionChanged();
private:
    enum PanelId { Mag = 0, Ang = 1, Combo = 2, Seg = 3 };
    void buildUi();
    void recompute();      // fields (σ, range) changed
    void refreshPanels();  // display-only changes
    void rebuildSegmentRows();
    void updateArrows();
    bool arrowsOn(int panel) const;
    std::vector<Dpc::Segment> segments() const;

    ImagePtr m_src;
    QString m_source;
    Dpc::Fields m_f;
    std::vector<Dpc::Arrow> m_arrows;
    double m_arrowRef = 1;
    DisplayParams m_dispMag, m_dispAng;
    int m_focus = Mag;
    std::vector<double> m_areaFrac;

    struct SegRow { double lo, hi; QColor color; };
    std::vector<SegRow> m_segs;
    int m_active = 0;
    int m_layoutMask = -1;  // visible-panel set the grid was last laid out for

    QWidget* m_boxes[4] = {};
    QLabel* m_titles[4] = {};
    ImageView* m_views[4] = {};
    QGridLayout* m_grid = nullptr;

    QDoubleSpinBox* m_sigma;
    QButtonGroup* m_range;
    QCheckBox* m_show[4];
    QCheckBox* m_bright;
    QCheckBox* m_arrowsOn;
    QComboBox* m_arrowsWhere;
    QSpinBox* m_step;
    QDoubleSpinBox* m_len;
    QDoubleSpinBox* m_thick;
    QComboBox* m_style;
    QCheckBox* m_prop;
    QPushButton* m_colorBtn;
    QColor m_arrowColor = Qt::white;
    QCheckBox* m_flip;
    QCheckBox* m_segOn;
    QDoubleSpinBox* m_opacity;
    QComboBox* m_paint;
    QCheckBox* m_picker;
    AngleBar* m_bar;
    QVBoxLayout* m_segList;
    QWidget* m_segBox;
    QTimer m_timer;
};
