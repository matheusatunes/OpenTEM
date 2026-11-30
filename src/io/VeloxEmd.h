#pragma once
#include "core/ImageData.h"
#include "core/SpectrumImage.h"
#include <QImage>
#include <QString>
#include <nlohmann/json.hpp>
#include <memory>
#include <string>
#include <vector>

// Reader for Thermo Fisher / FEI Velox .emd files (HDF5).
// Opening is cheap: only the structure, titles and metadata are read.
// Pixel data is read on demand, one frame at a time.
class VeloxEmd {
public:
    struct Signal {
        enum Kind { Image, Spectrum, SpectrumImage } kind = Image;
        std::string path;       // e.g. /Data/Image/<uuid>
        QString title;
        int width = 0, height = 0, frames = 1, channels = 0;
        bool complex = false;
        nlohmann::json meta;    // parsed Metadata JSON (frame 0)
    };

    ~VeloxEmd();
    static std::unique_ptr<VeloxEmd> open(const QString& path, QString* error = nullptr);
    // Thumbnail stored by Velox inside the file (fast, no pixel reading).
    static QImage readThumbnail(const QString& path);

    const QString& filePath() const { return m_path; }
    QString fileName() const;
    int version() const { return m_version; }
    const std::vector<Signal>& signalList() const { return m_signals; }

    // frame = -1 averages all frames of a series.
    ImagePtr loadImage(int index, int frame = 0) const;
    SpectrumPtr loadSpectrum(int index) const;
    // Metadata JSON of one frame of a series (e.g. per-frame camera TimeStamp in µs).
    nlohmann::json frameMetadata(int index, int frame) const;
    SpectrumPtr sumOfSpectra() const;  // sum of all EDX detector spectra
    bool hasSpectrumImage() const;
    // Read all EDX event streams into memory (summing detector segments later).
    EdsPtr loadEdsStreams(QString* error = nullptr) const;
    // Element names of the maps Velox saved in the file (e.g. Al, Cu …).
    QStringList savedMapElements() const;

    static QList<QPair<QString, QString>> describe(const nlohmann::json& meta, const Signal& s);

private:
    VeloxEmd() = default;
    void scan();
    QString m_path;
    long long m_file = -1;  // hid_t
    int m_version = 0;
    std::vector<Signal> m_signals;
};
