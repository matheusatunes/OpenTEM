#pragma once
// In situ TEM workspace (heating): movie playback, heating-log import (AXON) and synchronisation
// with hand-set start/end offsets, plots of T / R / I / V / P, drift correction, a data label
// (position and size adjustable, drawn identically on screen and in exports) and video export
// (MP4 / WebM / GIF / AVI / PNG frames) with chosen frame rate, frame step, range and resolution.
#include "core/InSitu.h"
#include <QFuture>
#include <QFutureWatcher>
#include <QWidget>
#include <atomic>
#include <deque>
#include <functional>
#include <map>
#include <memory>

class ImageView;
class XYPlot;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QSlider;
class QSpinBox;
class QTimer;
class QToolButton;
class QHBoxLayout;
class QVBoxLayout;
class QGridLayout;

class InSituTab : public QWidget {
    Q_OBJECT
public:
    // `movie` is a Velox .emd series, a DM stack or a folder of DM frames.
    InSituTab(std::shared_ptr<InSitu::Movie> movie, QWidget* parent = nullptr);
    ~InSituTab() override;
    QList<ImageView*> views() const;
    QString title() const;
    bool loadLog(const QString& path, QString* err = nullptr);
    bool busy() const { return m_busy; }
    int currentFrame() const { return m_cur; }
    void goToFrame(int k) { showFrame(k); }
    void showExpressionEditor() { openExpressionEditor(); }
    // the label exactly as drawn on frame k (for tests / reports)
    QStringList labelText(int k) const { return labelFor(k); }
signals:
    void timesLoaded();
    void driftFinished();
    void exportFinished();

private:
    void buildUi();
    QWidget* buildSide();
    void showFrame(int k);
    void request(int k);
    void present(ImagePtr raw);
    void refreshInfo();
    void refreshPlots(bool resetView = false);
    void rebuildChannels();
    void updateMarkers();
    void openExpressionEditor();
    void setLog(std::shared_ptr<InSitu::HeatLog> log, bool resetSync);
    void refreshExportInfo();
    void applySync(bool fromStart);
    void saveState() const;
    void restoreState();
    double logTimeOf(int frame) const;
    int frameOfLogTime(double logT) const;
    void startTimes();
    void estimateDrift();
    void exportVideo();
    void setBusy(const QString& what, bool busy);
    void setProgress(int done, int total, const QString& text);
    QStringList labelFor(int frame) const;

    std::shared_ptr<InSitu::Movie> m_movie;
    std::shared_ptr<InSitu::HeatLog> m_log;
    InSitu::Sync m_sync;
    InSitu::Label m_label;
    std::vector<QPointF> m_shifts;
    QRect m_crop;
    int m_cur = 0;
    double m_vmin = 0, m_vmax = 0;
    bool m_levelsSet = false, m_firstShown = false;
    QSize m_lastSize;

    // frame loading (background, small cache)
    QFutureWatcher<ImagePtr>* m_loadW = nullptr;
    int m_loading = -1, m_pending = -1;
    std::map<int, ImagePtr> m_cache;
    std::deque<int> m_cacheOrder;
    ImagePtr m_shownRaw;

    // long jobs (time stamps, drift, export)
    QFuture<void> m_job;
    std::atomic<bool> m_abort{false};
    bool m_busy = false;

    // widgets
    ImageView* m_view = nullptr;
    QSlider* m_slider = nullptr;
    QSpinBox* m_frameSpin = nullptr;
    QToolButton* m_playBtn = nullptr;
    QComboBox* m_speed = nullptr;
    QTimer* m_timer = nullptr;
    QLabel* m_frameInfo = nullptr;
    std::vector<XYPlot*> m_plots;
    std::vector<QToolButton*> m_chBtn;
    QHBoxLayout* m_chRow = nullptr;
    QVBoxLayout* m_plotLayout = nullptr;
    QGridLayout* m_labChGrid = nullptr;
    std::function<void()> m_syncLabel;
    QWidget* m_progBox = nullptr;
    QProgressBar* m_prog = nullptr;
    QLabel* m_progLabel = nullptr;
    QPushButton* m_cancel = nullptr;
    QLabel* m_movieInfo = nullptr;
    QLabel* m_logInfo = nullptr;
    QDoubleSpinBox* m_syncStart = nullptr;
    QDoubleSpinBox* m_syncEnd = nullptr;
    QCheckBox* m_keepDuration = nullptr;
    QLabel* m_syncInfo = nullptr;
    QComboBox* m_contrast = nullptr;
    QComboBox* m_cmap = nullptr;
    QSpinBox* m_driftStep = nullptr;
    QSpinBox* m_driftSmooth = nullptr;
    QCheckBox* m_driftRoi = nullptr;
    QCheckBox* m_driftApply = nullptr;
    QLabel* m_driftInfo = nullptr;
    QPushButton* m_driftBtn = nullptr;
    QCheckBox* m_labShow = nullptr;
    std::vector<QCheckBox*> m_labCh;
    QComboBox* m_labTime = nullptr;
    QCheckBox* m_labFrame = nullptr;
    QSpinBox* m_labDec = nullptr;
    QComboBox* m_labPos = nullptr;
    QDoubleSpinBox* m_labX = nullptr;
    QDoubleSpinBox* m_labY = nullptr;
    QDoubleSpinBox* m_labSize = nullptr;
    QToolButton* m_labColor = nullptr;
    QCheckBox* m_labBox = nullptr;
    QToolButton* m_labPick = nullptr;
    QComboBox* m_expFormat = nullptr;
    QSpinBox* m_expFrom = nullptr;
    QSpinBox* m_expTo = nullptr;
    QSpinBox* m_expStep = nullptr;
    QDoubleSpinBox* m_expFps = nullptr;
    QComboBox* m_expRes = nullptr;
    QSpinBox* m_expWidth = nullptr;
    QSpinBox* m_expQuality = nullptr;
    QCheckBox* m_expLabel = nullptr;
    QCheckBox* m_expScaleBar = nullptr;
    QLabel* m_expInfo = nullptr;
    QPushButton* m_expBtn = nullptr;
};
