// Quantum Detectors Merlin (Medipix3) .mib files: one ASCII header per frame followed by the pixels.
//
// Header (comma separated, padded to "data offset" bytes):
//   MQ1, sequence, data offset, chips, width, height, pixel type (U01/U08/U16/U32/R64), sensor layout, chip select,
//   timestamp, shutter time (s), counter, colour mode, gain mode, thresholds 0–7 (keV), DACs …, and in newer
//   firmware "MQ1A", extended timestamp, shutter time (ns), counter depth (bits).
// Frame pixels are already assembled into the full image (quad detectors: 2×2 chips → 512×512) and stored
// BIG-ENDIAN, so 16/32-bit frames are byte-swapped on the fly (decodeFrame); 8-bit frames are used in place.
// The scan size is not stored: square if the frame count is a square number, else one row (set width × height).
// Raw (R64) and 1-bit (U01) frames are not supported.
#include "FourD.h"
#include <QFileInfo>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace FourD {

bool Dataset::isMibCandidate(const QString& path) {
    if (QFileInfo(path).suffix().toLower() == "mib") return true;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    return f.read(4) == "MQ1,";
}

std::unique_ptr<Dataset> Dataset::openMib(const QString& path, QString* err) {
    auto fail = [&](const QString& m) {
        if (err) *err = m;
        return std::unique_ptr<Dataset>();
    };
    auto d = std::make_unique<Dataset>();
    d->path = path;
    d->m_file.setFileName(path);
    if (!d->m_file.open(QIODevice::ReadOnly)) return fail("Cannot open " + path);
    const qint64 size = d->m_file.size();
    const QByteArray h0 = d->m_file.read(qMin<qint64>(size, 4096));
    if (!h0.startsWith("MQ1,")) return fail("Not a Merlin .mib file (no MQ1 header).");
    const QStringList F = QString::fromLatin1(h0).split(',');
    if (F.size() < 11) return fail("Merlin header is too short.");
    bool ok1, ok2, ok3, ok4;
    const int hdr = F[2].trimmed().toInt(&ok1);
    const int chips = F[3].trimmed().toInt();
    const int w = F[4].trimmed().toInt(&ok2), hgt = F[5].trimmed().toInt(&ok3);
    const QString type = F[6].trimmed();
    F[1].trimmed().toInt(&ok4);
    if (!ok1 || !ok2 || !ok3 || !ok4 || hdr < 64 || hdr > h0.size() || w <= 0 || hgt <= 0 || w > 4096 || hgt > 4096)
        return fail("Merlin header is inconsistent.");
    int bpp = 0;
    if (type == "U08") bpp = 1;
    else if (type == "U16") bpp = 2;
    else if (type == "U32") bpp = 4;
    else if (type == "R64")
        return fail("This .mib file was saved in raw mode (R64), which OpenTEM cannot read yet. "
                    "Save from Merlin with a fixed pixel depth (U08 / U16 / U32), or convert it first.");
    else if (type == "U01") return fail("1-bit Merlin frames (U01) are not supported yet.");
    else return fail("Unknown Merlin pixel type \"" + type + "\".");

    const qint64 stride = hdr + qint64(w) * hgt * bpp;
    const qint64 nFrames = size / stride;
    if (nFrames < 1) return fail("The .mib file does not contain a complete frame.");
    // every frame must start with its own header: check the second and the last one
    auto headerAt = [&](qint64 frame) {
        d->m_file.seek(frame * stride);
        return d->m_file.read(4) == "MQ1,";
    };
    if ((nFrames > 1 && !headerAt(1)) || !headerAt(nFrames - 1))
        return fail("Frame headers are not where expected: the file mixes frame sizes or is not a plain Merlin stack.");

    d->format = "Quantum Detectors Merlin (.mib)";
    d->dpW = w, d->dpH = hgt;
    d->exposureMs = F[10].trimmed().toDouble() * 1000.0;
    int depthBits = 0;
    const int ext = F.indexOf("MQ1A");
    if (ext >= 0 && ext + 3 < F.size()) depthBits = F[ext + 3].trimmed().toInt();
    if (nFrames > INT32_MAX) return fail("Too many frames.");
    d->framesInFile = int(nFrames);

    d->m_map = d->m_file.map(0, size);
    if (!d->m_map) return fail("Cannot memory-map " + path);
    d->m_data = d->m_map + hdr;
    d->m_stride = stride;
    if (bpp == 1) {
        d->bytesPerPixel = 1;  // used in place
    } else {
        d->bytesPerPixel = 2;  // decoded to 16-bit
        d->m_codec = bpp == 2 ? Codec::U16BE : Codec::U32BE;
        d->accessNote = bpp == 2 ? "big-endian (converted on the fly)" : "32-bit (converted on the fly, counts above 65535 clipped)";
    }

    const int sq = int(std::lround(std::sqrt(double(nFrames))));
    if (qint64(sq) * sq == nFrames) d->headerW = d->headerH = sq;
    else d->headerW = int(nFrames), d->headerH = 1;
    d->scanW = d->rowStride = d->headerW;
    d->scanH = d->headerH;
    d->frames = d->scanW * d->scanH;

    auto& P = d->properties;
    P << qMakePair(QString("§4D-STEM dataset"), QString());
    P << qMakePair(QString("Format"), d->format);
    P << qMakePair(QString("Detector"), QString("Merlin, %1 chip(s), layout %2").arg(chips).arg(F.size() > 7 ? F[7].trimmed() : QString("?")));
    P << qMakePair(QString("Patterns"), QString::number(nFrames));
    P << qMakePair(QString("Scan"), sq * qint64(sq) == nFrames ? QString("%1 × %2 (assumed square: the scan size is not stored)").arg(sq).arg(sq)
                                                               : QString("%1 positions (scan size not stored: set width × height)").arg(nFrames));
    P << qMakePair(QString("Pattern size"), QString("%1 × %2 px, %3").arg(w).arg(hgt).arg(type));
    if (depthBits > 0)
        P << qMakePair(QString("Counter depth"), QString("%1-bit (saturates at %2)").arg(depthBits).arg((1LL << std::min(depthBits, 62)) - 1));
    if (d->exposureMs > 0) P << qMakePair(QString("Exposure"), QString("%1 ms per pattern").arg(d->exposureMs, 0, 'g', 4));
    if (F.size() > 14) P << qMakePair(QString("Threshold 0"), QString("%1 keV").arg(F[14].trimmed().toDouble(), 0, 'g', 4));
    if (F.size() > 9) P << qMakePair(QString("First frame"), F[9].trimmed());
    if (size % stride) P << qMakePair(QString("Note"), QString("file ends with an incomplete frame (ignored)"));
    P << qMakePair(QString("Calibration"), QString("not stored in the file"));
    P << qMakePair(QString("Scan step"), QString("not stored in the file"));
    return d;
}

void Dataset::decodeMib(int pos, uint16_t* out) const {
    const size_t n = size_t(dpW) * dpH;
    const uchar* p = m_data + qint64(frameOf(pos)) * m_stride;
    if (m_codec == Codec::U16BE) {
        for (size_t k = 0; k < n; ++k) out[k] = uint16_t(p[2 * k] << 8 | p[2 * k + 1]);
    } else {
        for (size_t k = 0; k < n; ++k) {
            const uint32_t v = uint32_t(p[4 * k]) << 24 | uint32_t(p[4 * k + 1]) << 16 | uint32_t(p[4 * k + 2]) << 8 | p[4 * k + 3];
            out[k] = uint16_t(std::min<uint32_t>(v, 65535));
        }
    }
}

}  // namespace FourD
