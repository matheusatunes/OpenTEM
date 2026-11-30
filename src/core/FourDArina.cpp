// Dectris ARINA / EIGER NeXus (NXmx) 4D-STEM files: *_master.h5 + *_data_NNNNNN.h5, frames stored as one HDF5
// chunk each, compressed with the bitshuffle filter (32008) in LZ4 mode.
//
// The data files are memory-mapped and every frame's compressed chunk is located once: the first and last chunk
// come from the HDF5 chunk index, the ones in between by walking the file (each chunk's length follows from its
// own block headers; HDF5 index nodes between chunks are skipped). The walk is checked against the index and the
// exact per-chunk lookup is used if it ever disagrees. Frames are then decoded on the fly (LZ4 + bit-unshuffle,
// implemented here: no HDF5 filter plugin or liblz4 needed), in parallel and without any HDF5 calls.
#include "FourD.h"
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <hdf5.h>

namespace FourD {

namespace {
uint64_t be64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = v << 8 | p[i];
    return v;
}
uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

// LZ4 block format (no frame header). Returns bytes written or −1.
long lz4Decode(const uint8_t* src, size_t n, uint8_t* dst, size_t cap) {
    const uint8_t *ip = src, *ie = src + n;
    uint8_t *op = dst, *oe = dst + cap;
    while (ip < ie) {
        const unsigned tok = *ip++;
        size_t lit = tok >> 4;
        if (lit == 15) {
            unsigned b;
            do {
                if (ip >= ie) return -1;
                b = *ip++;
                lit += b;
            } while (b == 255);
        }
        if (ip + lit > ie || op + lit > oe) return -1;
        std::memcpy(op, ip, lit);
        ip += lit, op += lit;
        if (ip >= ie) break;  // the last sequence has literals only
        if (ip + 2 > ie) return -1;
        const size_t off = size_t(ip[0]) | size_t(ip[1]) << 8;
        ip += 2;
        if (off == 0 || off > size_t(op - dst)) return -1;
        size_t ml = tok & 15;
        if (ml == 15) {
            unsigned b;
            do {
                if (ip >= ie) return -1;
                b = *ip++;
                ml += b;
            } while (b == 255);
        }
        ml += 4;
        if (op + ml > oe) return -1;
        const uint8_t* m = op - off;
        if (off >= ml) std::memcpy(op, m, ml);
        else
            for (size_t i = 0; i < ml; ++i) op[i] = m[i];  // overlapping match
        op += ml;
    }
    return long(op - dst);
}

// Inverse of bitshuffle's bit transpose for one block of `size` elements (multiple of 8) of `es` bytes
// (bshuf_untrans_bit_elem_scal: byte/bit-row transpose, then 8×8 bit transposes).
void bitUnshuffle(const uint8_t* in, uint8_t* out, size_t size, size_t es, uint8_t* tmp) {
    const size_t nrow = size / 8;
    for (size_t jj = 0; jj < es; ++jj)
        for (size_t ii = 0; ii < nrow; ++ii)
            for (size_t kk = 0; kk < 8; ++kk) tmp[ii * 8 * es + jj * 8 + kk] = in[(jj * 8 + kk) * nrow + ii];
    const size_t nbyte = es * size;
    for (size_t jj = 0; jj < 8 * es; jj += 8)
        for (size_t ii = 0; ii + 8 * es - 1 < nbyte; ii += 8 * es) {
            uint64_t x, t;
            std::memcpy(&x, tmp + ii + jj, 8);
            t = (x ^ (x >> 7)) & 0x00AA00AA00AA00AAULL;
            x = x ^ t ^ (t << 7);
            t = (x ^ (x >> 14)) & 0x0000CCCC0000CCCCULL;
            x = x ^ t ^ (t << 14);
            t = (x ^ (x >> 28)) & 0x00000000F0F0F0F0ULL;
            x = x ^ t ^ (t << 28);
            for (size_t kk = 0; kk < 8; ++kk) {
                out[ii + jj / 8 + kk * es] = uint8_t(x);
                x >>= 8;
            }
        }
}

// Bitshuffle block size (elements) from a chunk header: a multiple of 8 (smaller blocks would never advance
// the decode loop) and at most 16 MB, so a corrupt header can neither hang nor exhaust memory.
bool blockSizeOk(uint32_t bs, size_t es) { return bs >= 8 && bs % 8 == 0 && size_t(bs) * es <= (16u << 20); }

// Length of a bitshuffle-LZ4 chunk, from its headers (0 if it does not parse).
size_t chunkLength(const uint8_t* c, size_t avail, size_t es) {
    if (avail < 12 || es == 0 || es > 8) return 0;
    const uint64_t total = be64(c);
    uint32_t bs = be32(c + 8) / uint32_t(es);
    if (bs == 0) bs = uint32_t(8192 / es);
    if (!blockSizeOk(bs, es)) return 0;
    const size_t nelem = total / es;
    size_t done = 0;
    const uint8_t* ip = c + 12;
    const uint8_t* ie = c + avail;
    while (done + 8 <= nelem) {
        size_t cur = std::min<size_t>(bs, nelem - done);
        cur -= cur % 8;
        if (ip + 4 > ie) return 0;
        ip += 4 + be32(ip);
        if (ip > ie) return 0;
        done += cur;
    }
    const size_t len = size_t(ip - c) + (nelem - done) * es;
    return len <= avail ? len : 0;
}
}  // namespace

bool bslz4Decode(const uint8_t* c, size_t n, uint8_t* out, size_t outBytes, size_t es) {
    if (n < 12 || es == 0 || es > 8) return false;
    const uint64_t total = be64(c);
    if (total != outBytes) return false;
    uint32_t bs = be32(c + 8) / uint32_t(es);
    if (bs == 0) bs = uint32_t(8192 / es);
    if (!blockSizeOk(bs, es)) return false;
    const size_t nelem = total / es;
    thread_local std::vector<uint8_t> blk, tmp;
    blk.resize(size_t(bs) * es);
    tmp.resize(size_t(bs) * es);
    const uint8_t* ip = c + 12;
    const uint8_t* ie = c + n;
    size_t done = 0;
    while (done + 8 <= nelem) {
        size_t cur = std::min<size_t>(bs, nelem - done);
        cur -= cur % 8;
        if (ip + 4 > ie) return false;
        const uint32_t cs = be32(ip);
        ip += 4;
        if (ip + cs > ie) return false;
        if (lz4Decode(ip, cs, blk.data(), cur * es) != long(cur * es)) return false;
        ip += cs;
        bitUnshuffle(blk.data(), out + done * es, cur, es, tmp.data());
        done += cur;
    }
    const size_t rest = (nelem - done) * es;  // < 8 trailing elements are stored as they are
    if (rest) {
        if (ip + rest > ie) return false;
        std::memcpy(out + done * es, ip, rest);
    }
    return true;
}

namespace {
struct H5Silence {
    H5E_auto2_t fn = nullptr;
    void* data = nullptr;
    H5Silence() {
        H5Eget_auto2(H5E_DEFAULT, &fn, &data);
        H5Eset_auto2(H5E_DEFAULT, nullptr, nullptr);
    }
    ~H5Silence() { H5Eset_auto2(H5E_DEFAULT, fn, data); }
};
bool exists(hid_t f, const char* path) {
    // check each component (H5Lexists fails on missing intermediate groups)
    QString p;
    for (const QString& part : QString(path).split('/', Qt::SkipEmptyParts)) {
        p += "/" + part;
        if (H5Lexists(f, p.toUtf8().constData(), H5P_DEFAULT) <= 0) return false;
    }
    return true;
}
bool readDouble(hid_t f, const char* path, double* v) {
    if (!exists(f, path)) return false;
    hid_t d = H5Dopen2(f, path, H5P_DEFAULT);
    if (d < 0) return false;
    hid_t s = H5Dget_space(d);
    const bool ok = H5Sget_simple_extent_npoints(s) == 1 && H5Dread(d, H5T_NATIVE_DOUBLE, H5S_ALL, H5S_ALL, H5P_DEFAULT, v) >= 0;
    H5Sclose(s);
    H5Dclose(d);
    return ok;
}
QString readString(hid_t f, const char* path) {
    if (!exists(f, path)) return {};
    hid_t d = H5Dopen2(f, path, H5P_DEFAULT);
    if (d < 0) return {};
    QString out;
    hid_t t = H5Dget_type(d);
    if (H5Tget_class(t) == H5T_STRING) {
        if (H5Tis_variable_str(t) > 0) {
            char* s = nullptr;
            hid_t mt = H5Tcopy(H5T_C_S1);
            H5Tset_size(mt, H5T_VARIABLE);
            if (H5Dread(d, mt, H5S_ALL, H5S_ALL, H5P_DEFAULT, &s) >= 0 && s) {
                out = QString::fromUtf8(s);
                H5free_memory(s);
            }
            H5Tclose(mt);
        } else {
            const size_t n = H5Tget_size(t);
            QByteArray b(int(n) + 1, '\0');
            hid_t mt = H5Tcopy(t);
            if (H5Dread(d, mt, H5S_ALL, H5S_ALL, H5P_DEFAULT, b.data()) >= 0) out = QString::fromUtf8(b.constData()).trimmed();
            H5Tclose(mt);
        }
    }
    H5Tclose(t);
    H5Dclose(d);
    return out;
}
}  // namespace

bool Dataset::isArinaCandidate(const QString& path) {
    const QString s = QFileInfo(path).suffix().toLower();
    return s == "h5" || s == "hdf5" || s == "nxs";
}

std::unique_ptr<Dataset> Dataset::openArina(const QString& pathIn, QString* err) {
    auto fail = [&](const QString& m) {
        if (err) *err = m;
        return std::unique_ptr<Dataset>();
    };
    H5Silence quiet;
    // a data file: use its master if it is there (all data files of the scan)
    QString path = pathIn;
    static const QRegularExpression dataRe(R"(^(.*)_data_\d+\.h5$)");
    if (auto m = dataRe.match(path); m.hasMatch() && QFileInfo::exists(m.captured(1) + "_master.h5")) path = m.captured(1) + "_master.h5";
    const QDir dir = QFileInfo(path).absoluteDir();

    hid_t mf = H5Fopen(QFile::encodeName(path).constData(), H5F_ACC_RDONLY, H5P_DEFAULT);
    if (mf < 0) return fail("Not an HDF5 file (or it cannot be read).");
    // data files: links data_000001 … in /entry/data (master), or /entry/data/data itself (single data file)
    QStringList files;
    if (exists(mf, "/entry/data")) {
        hid_t g = H5Gopen2(mf, "/entry/data", H5P_DEFAULT);
        H5G_info_t gi;
        if (g >= 0 && H5Gget_info(g, &gi) >= 0) {
            QStringList names;
            for (hsize_t i = 0; i < gi.nlinks; ++i) {
                char nm[256] = {};
                if (H5Lget_name_by_idx(g, ".", H5_INDEX_NAME, H5_ITER_INC, i, nm, sizeof nm, H5P_DEFAULT) > 0) names << QString::fromUtf8(nm);
            }
            names.sort();
            for (const QString& n : names) {
                if (!n.startsWith("data_")) continue;
                H5L_info_t li;
                if (H5Lget_info(g, n.toUtf8().constData(), &li, H5P_DEFAULT) < 0 || li.type != H5L_TYPE_EXTERNAL) continue;
                std::vector<char> buf(li.u.val_size + 1);
                const char *file = nullptr, *obj = nullptr;
                if (H5Lget_val(g, n.toUtf8().constData(), buf.data(), buf.size(), H5P_DEFAULT) >= 0 &&
                    H5Lunpack_elink_val(buf.data(), buf.size(), nullptr, &file, &obj) >= 0 && file)
                    files << dir.absoluteFilePath(QString::fromUtf8(file));
            }
        }
        if (g >= 0) H5Gclose(g);
    }
    if (files.isEmpty() && exists(mf, "/entry/data/data")) files << path;
    if (files.isEmpty()) {
        H5Fclose(mf);
        return fail("No 4D-STEM data in this HDF5 file (expected a Dectris ARINA / NeXus master file with /entry/data/data_* "
                    "links, or a data file with /entry/data/data).");
    }
    for (const QString& f : files)
        if (!QFileInfo::exists(f)) {
            H5Fclose(mf);
            return fail("Data file missing: " + QFileInfo(f).fileName() + " (keep the master and data files together).");
        }

    auto d = std::unique_ptr<Dataset>(new Dataset);
    d->path = path;
    d->format = "Dectris ARINA / NeXus HDF5 (bitshuffle-LZ4)";
    // ---- metadata (master, or the single data file)
    double v = 0;
    const char* ds = "/entry/instrument/detector/detectorSpecific/";
    auto num = [&](const QString& p, double* out) { return readDouble(mf, p.toUtf8().constData(), out); };
    if (num(QString(ds) + "photon_energy", &v) && v > 1000) d->energyKeV = v / 1000.0;  // Dectris stores the beam energy as "photon energy" (eV)
    double frameTime = 0, countTime = 0, sat = 0;
    num("/entry/instrument/detector/frame_time", &frameTime);
    num("/entry/instrument/detector/count_time", &countTime);
    num("/entry/instrument/detector/saturation_value", &sat);
    d->exposureMs = countTime * 1000.0;
    const QString desc = readString(mf, "/entry/instrument/detector/description");
    const QString roi = readString(mf, (QString(ds) + "roi_mode").toUtf8().constData());
    const QString date = readString(mf, (QString(ds) + "data_collection_date").toUtf8().constData());
    const QString sw = readString(mf, (QString(ds) + "software_version").toUtf8().constData());
    // pixel mask (non-zero = excluded)
    std::vector<uint32_t> pmask;
    if (exists(mf, (QString(ds) + "pixel_mask").toUtf8().constData())) {
        hid_t pd = H5Dopen2(mf, (QString(ds) + "pixel_mask").toUtf8().constData(), H5P_DEFAULT);
        hid_t ps = H5Dget_space(pd);
        pmask.resize(size_t(H5Sget_simple_extent_npoints(ps)));
        if (H5Dread(pd, H5T_NATIVE_UINT32, H5S_ALL, H5S_ALL, H5P_DEFAULT, pmask.data()) < 0) pmask.clear();
        H5Sclose(ps);
        H5Dclose(pd);
    }
    H5Fclose(mf);

    // ---- data files: dimensions, codec, chunk locations
    qint64 total = 0;
    for (int fi = 0; fi < files.size(); ++fi) {
        hid_t f = H5Fopen(QFile::encodeName(files[fi]).constData(), H5F_ACC_RDONLY, H5P_DEFAULT);
        if (f < 0) return fail("Cannot open " + QFileInfo(files[fi]).fileName());
        hid_t dset = H5Dopen2(f, "/entry/data/data", H5P_DEFAULT);
        if (dset < 0) {
            H5Fclose(f);
            return fail(QFileInfo(files[fi]).fileName() + " has no /entry/data/data.");
        }
        hid_t sp = H5Dget_space(dset), ty = H5Dget_type(dset), pl = H5Dget_create_plist(dset);
        hsize_t dims[3] = {0, 0, 0};
        const int nd = H5Sget_simple_extent_dims(sp, dims, nullptr);
        const size_t es = H5Tget_size(ty);
        bool okCodec = H5Pget_layout(pl) == H5D_CHUNKED && H5Pget_nfilters(pl) == 1;
        unsigned cd[8] = {};
        if (okCodec) {
            unsigned flags;
            size_t ncd = 8;
            char nm[64];
            const H5Z_filter_t fid = H5Pget_filter2(pl, 0, &flags, &ncd, cd, sizeof nm, nm, nullptr);
            hsize_t ch[3] = {0, 0, 0};
            H5Pget_chunk(pl, 3, ch);
            okCodec = fid == 32008 && ncd >= 5 && cd[4] == 2 && ch[0] == 1;  // bitshuffle, LZ4, one frame per chunk
        }
        auto cleanup = [&] {
            H5Pclose(pl);
            H5Tclose(ty);
            H5Sclose(sp);
            H5Dclose(dset);
            H5Fclose(f);
        };
        if (nd != 3 || es != 2 || !okCodec) {
            cleanup();
            return fail(QString("%1: unsupported layout (need N × H × W 16-bit frames, one per chunk, bitshuffle-LZ4).").arg(QFileInfo(files[fi]).fileName()));
        }
        if (fi == 0) d->dpH = int(dims[1]), d->dpW = int(dims[2]);
        else if (int(dims[1]) != d->dpH || int(dims[2]) != d->dpW) {
            cleanup();
            return fail("Data files have different pattern sizes.");
        }
        const size_t n = dims[0];
        auto chunkAt = [&](hsize_t i, haddr_t* addr, hsize_t* size) {
            hsize_t off[3] = {i, 0, 0};
            unsigned fm;
            return H5Dget_chunk_info_by_coord(dset, off, &fm, addr, size) >= 0 && *addr != HADDR_UNDEF;
        };
        haddr_t a0 = 0, aN = 0;
        hsize_t s0 = 0, sN = 0;
        if (n == 0 || !chunkAt(0, &a0, &s0) || !chunkAt(n - 1, &aN, &sN)) {
            cleanup();
            return fail(QFileInfo(files[fi]).fileName() + ": cannot locate the compressed frames.");
        }
        auto qf = std::make_unique<QFile>(files[fi]);
        if (!qf->open(QIODevice::ReadOnly)) {
            cleanup();
            return fail("Cannot open " + files[fi]);
        }
        const qint64 fsize = qf->size();
        uchar* map = qf->map(0, fsize);
        if (!map) {
            cleanup();
            return fail("Cannot memory-map " + files[fi]);
        }
        // walk the chain from the first chunk; header signature = the first chunk's 12 header bytes
        const size_t base = d->m_chunkPtr.size();
        d->m_chunkPtr.resize(base + n);
        d->m_chunkLen.resize(base + n);
        uint8_t sig[12];
        std::memcpy(sig, map + a0, 12);
        size_t pos = size_t(a0);
        bool chainOk = true;
        for (size_t i = 0; i < n && chainOk; ++i) {
            if (std::memcmp(map + pos, sig, 12) != 0) {
                size_t q = pos;
                while (q + 12 <= size_t(fsize) && std::memcmp(map + q, sig, 12) != 0) ++q;
                if (q + 12 > size_t(fsize)) chainOk = false;
                pos = q;
            }
            const size_t len = chainOk ? chunkLength(map + pos, size_t(fsize) - pos, es) : 0;
            if (!len) chainOk = false;
            d->m_chunkPtr[base + i] = map + pos;
            d->m_chunkLen[base + i] = uint32_t(len);
            pos += len;
        }
        chainOk = chainOk && d->m_chunkPtr[base + n - 1] == map + aN && d->m_chunkLen[base + n - 1] == sN;
        if (!chainOk) {  // exact (slow) lookup of every chunk
            for (size_t i = 0; i < n; ++i) {
                haddr_t a;
                hsize_t s;
                if (!chunkAt(i, &a, &s)) {
                    cleanup();
                    return fail(QFileInfo(files[fi]).fileName() + QString(": frame %1 has no data.").arg(i));
                }
                d->m_chunkPtr[base + i] = map + a;
                d->m_chunkLen[base + i] = uint32_t(s);
            }
        }
        d->m_maps.push_back(map);
        d->m_files.push_back(std::move(qf));
        cleanup();
        total += qint64(n);
    }
    d->bytesPerPixel = 2;
    d->m_codec = Codec::Bslz4;
    d->accessNote = "compressed (decoded on the fly)";
    d->framesInFile = int(total);
    // scan shape is not stored: square if the count is a square number
    const int sq = int(std::lround(std::sqrt(double(total))));
    if (qint64(sq) * sq == total) d->headerW = d->headerH = sq;
    else d->headerW = int(total), d->headerH = 1;
    d->scanW = d->rowStride = d->headerW;
    d->scanH = d->headerH;
    d->frames = d->scanW * d->scanH;
    d->detectorMask.assign(size_t(d->dpW) * d->dpH, 0);
    if (pmask.size() == d->detectorMask.size())
        for (size_t i = 0; i < pmask.size(); ++i) d->detectorMask[i] = pmask[i] != 0;

    auto& P = d->properties;
    P << qMakePair(QString("§4D-STEM dataset"), QString());
    P << qMakePair(QString("Format"), d->format);
    if (!desc.isEmpty()) P << qMakePair(QString("Detector"), desc + (roi.isEmpty() ? QString() : " (" + roi + ")"));
    P << qMakePair(QString("Files"), QString("%1 data file(s) + master").arg(files.size()));
    P << qMakePair(QString("Patterns"), QString::number(total));
    P << qMakePair(QString("Scan"), sq * sq == total ? QString("%1 × %2 (assumed square: the scan size is not stored)").arg(sq).arg(sq)
                                                      : QString("%1 positions (scan size not stored: set width × height)").arg(total));
    P << qMakePair(QString("Pattern size"), QString("%1 × %2 px, 16-bit").arg(d->dpW).arg(d->dpH));
    if (d->energyKeV > 0) P << qMakePair(QString("Beam energy"), QString("%1 keV").arg(d->energyKeV));
    if (frameTime > 0) P << qMakePair(QString("Frame time"), QString("%1 µs").arg(frameTime * 1e6, 0, 'g', 4));
    if (countTime > 0) P << qMakePair(QString("Count time"), QString("%1 µs").arg(countTime * 1e6, 0, 'g', 4));
    if (sat > 0) P << qMakePair(QString("Saturation"), QString::number(sat));
    if (!date.isEmpty()) P << qMakePair(QString("Acquired"), date);
    if (!sw.isEmpty()) P << qMakePair(QString("Detector software"), sw);
    P << qMakePair(QString("Calibration"), QString("not stored in the file"));
    P << qMakePair(QString("Scan step"), QString("not stored in the file"));
    return d;
}

void Dataset::decodeFrame(int pos, uint16_t* out) const {
    if (m_codec == Codec::U16BE || m_codec == Codec::U32BE) return decodeMib(pos, out);
    const size_t f = size_t(frameOf(pos));
    const size_t bytes = size_t(dpW) * dpH * 2;
    if (f >= m_chunkPtr.size() || !bslz4Decode(m_chunkPtr[f], m_chunkLen[f], reinterpret_cast<uint8_t*>(out), bytes, 2))
        std::memset(out, 0, bytes);
}

}  // namespace FourD
