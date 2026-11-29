#pragma once
#include "io/Figure.h"
#include <QDialog>
#include <QFutureWatcher>
#include <atomic>
#include <functional>

class QCheckBox;
class QComboBox;
class QSpinBox;
class QDoubleSpinBox;
class QLineEdit;
class QLabel;
class QListWidget;
class QProgressBar;
class QPlainTextEdit;
class QPushButton;

// What the current workspace can export.
struct ExportSource {
    QString baseName;                    // e.g. file name without extension
    QString folder;                      // default output folder
    QList<Figure::Panel> current;        // current view (one or more panels)
    QList<Figure::Panel> allFile;        // every image tab of the file
    QList<ImagePtr> rawCurrent, rawAll;  // underlying data (raw formats)
    QList<SpectrumPtr> spectra;          // spectra (CSV / plot)
    QList<Figure::SpectrumMarker> markers;
};

struct ExportSettings {
    QStringList figFormats;              // png jpg tif svg pdf
    bool tiff32 = false, tiff16 = false, csv = false, npy = false, json = false;
    bool spectrumCsv = true, spectrumPlot = true;
    Figure::Options fig;
};

// Shared options panel (formats, annotations, resolution …).
class ExportOptions : public QWidget {
    Q_OBJECT
public:
    explicit ExportOptions(QWidget* parent = nullptr);
    ExportSettings settings() const;
signals:
    void changed();
private:
    QCheckBox* m_fmt[5];
    QCheckBox *m_t32, *m_t16, *m_csv, *m_npy, *m_json, *m_specCsv, *m_specPlot;
    QComboBox* m_content;
    QCheckBox *m_titles, *m_sb, *m_cb, *m_db, *m_chips;
    QComboBox *m_corner, *m_sbSize, *m_bg, *m_scale;
    QComboBox* m_sbText = nullptr;  // scale-bar text size
    QSpinBox *m_font, *m_cols, *m_panelW, *m_jpegQ;
};

class ExportDialog : public QDialog {
    Q_OBJECT
public:
    void reject() override;  // also stops a running export
    // Export the current view / file.
    ExportDialog(const ExportSource& src, QWidget* parent = nullptr);
    // Batch export of many .emd files.
    ExportDialog(const QStringList& files, const QString& folder, QWidget* parent = nullptr);
    ~ExportDialog() override;

private:
    void buildCommon(QWidget* top, bool batch);
    void updatePreview();
    void runCurrent();
    void runBatch();
    void log(const QString& s);

    bool m_batch = false;
    ExportSource m_src;
    ExportOptions* m_opts;
    QComboBox* m_scope = nullptr;
    QLineEdit* m_outDir;
    QLineEdit* m_pattern;
    QLabel* m_preview;
    QProgressBar* m_progress;
    QLabel* m_sizeInfo = nullptr;  // output size estimate (warns for huge figures)
    QPlainTextEdit* m_log;
    QPushButton* m_go;
    QPushButton* m_cancel;
    // batch
    QListWidget* m_files = nullptr;
    QLineEdit* m_filter = nullptr;
    QCheckBox *m_bImages = nullptr, *m_bDpc = nullptr, *m_bMaps = nullptr, *m_bSpectrum = nullptr, *m_bCombined = nullptr, *m_bSubdir = nullptr;
    QComboBox* m_bCmap = nullptr;
    std::atomic<bool> m_abort{false};
    QFutureWatcher<void> m_watcher;
};
