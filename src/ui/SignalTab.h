#pragma once
#include "core/ImageData.h"
#include "io/Export.h"
#include "ExtSources.h"
#include <QFutureWatcher>
#include <QVariantMap>
#include <QWidget>

class ImageView;
class SpectrumView;
class QSlider;
class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class VeloxEmd;

// One tab in the workspace: an image (from file or processed) or a spectrum.
class SignalTab : public QWidget {
    Q_OBJECT
public:
    // Image from a file signal (frames loaded on demand from `emd`).
    SignalTab(VeloxEmd* emd, int signalIndex, ImagePtr first, QWidget* parent = nullptr);
    // Processed image: recomputed whenever its parameters change.
    SignalTab(const QString& opId, const QVariantMap& params, ImagePtr input, const QRect& roi, int colormap, QWidget* parent = nullptr);
    // Fixed result image (e.g. image arithmetic).
    SignalTab(ImagePtr fixed, int colormap, QWidget* parent = nullptr);
    // Spectrum.
    SignalTab(SpectrumPtr spec, QWidget* parent = nullptr);

    bool isImage() const { return m_view != nullptr; }
    bool isDerived() const { return !m_opId.isEmpty(); }
    ImageView* view() const { return m_view; }
    SpectrumView* spectrumView() const { return m_spec; }
    ImagePtr image() const { return m_shown; }     // what is displayed (scalar)
    ImagePtr rawImage() const { return m_raw; }    // complex data kept for DPC
    SpectrumPtr spectrum() const { return m_spectrum; }
    const DisplayParams& display() const { return m_disp; }
    void setDisplay(const DisplayParams& d);
    QString title() const;
    void setLetter(const QString& l) { m_letter = l; }
    ImagePtr cropImage() const { return m_crop; }  // current live crop (null if none)
    QString letter() const { return m_letter; }

    const QString& opId() const { return m_opId; }
    const QVariantMap& params() const { return m_params; }
    void setParams(const QVariantMap& p);
    QString sourceTitle() const { return m_input ? m_input->title : QString(); }

    // Live crop: tiled panel that follows the rectangle selection.
    void startLiveCrop();
    void stopLiveCrop();
    ImageView* cropView() const { return m_cropView; }

    // Side view: the image next to a live result of one processing operation (FFT of the selection, a filter …),
    // recomputed when the frame or (for FFTs) the selection changes.
    void startSideView(const QString& opId = "fft");
    void stopSideView();
    bool hasSideView() const { return m_sidePanel != nullptr; }
    ImageView* sideView() const { return m_sideView; }
    ImagePtr sideImage() const { return m_side; }
signals:
    void openImage(ImagePtr img, int colormap);
    void cropViewCreated(ImageView* v);
    void imageReplaced();          // pixel data changed (frame, recompute, mode)
    void processRequested(const QString& opId);  // side view › Open as tab: a processed tab with editable parameters
    void titleChanged();

private:
    void buildImageUi();
    void setRaw(ImagePtr img, bool autoLevels, bool keepView);
    void loadFrame();
    void recompute();

    ImageView* m_view = nullptr;
    class QSplitter* m_split = nullptr;
    QWidget* m_cropPanel = nullptr;
    ImageView* m_cropView = nullptr;
    QLabel* m_cropTitle = nullptr;
    ImagePtr m_crop;
    int m_cropNo = 0;
    void updateCrop();
    QWidget* m_sidePanel = nullptr;
    ImageView* m_sideView = nullptr;
    QComboBox* m_sideCombo = nullptr;
    QPushButton* m_sideToTab = nullptr;
    QLabel* m_sideInfo = nullptr;
    QFutureWatcher<ImagePtr>* m_sideW = nullptr;
    bool m_sidePending = false;
    QString m_sideOp;
    QList<ExtSource> m_ext;   // other tabs offered in the list (refreshed when it opens)
    ExtSource m_sideExt;      // shown on the right when m_sideOp is empty
    QMetaObject::Connection m_sideExtConn;
    void fillSideCombo();
    void showSideExt(const ExtSource& e);
    ImagePtr m_side;
    void updateSide();
    SpectrumView* m_spec = nullptr;
    QSlider* m_frame = nullptr;
    QCheckBox* m_avg = nullptr;
    QLabel* m_frameLabel = nullptr;
    QComboBox* m_complexMode = nullptr;
    QLabel* m_busy = nullptr;

    VeloxEmd* m_emd = nullptr;
    int m_sig = -1;
    ImagePtr m_raw, m_shown;
    SpectrumPtr m_spectrum;
    DisplayParams m_disp;
    QString m_letter;

    // derived
    QString m_opId;
    QVariantMap m_params;
    ImagePtr m_input;
    QRect m_roi;
    QFutureWatcher<ImagePtr> m_watcher;
    bool m_pending = false;
};
