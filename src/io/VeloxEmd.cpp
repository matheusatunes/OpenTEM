#include "VeloxEmd.h"
#include "core/Units.h"
#include "core/Xray.h"
#include <hdf5.h>
#include <cstring>
#include <QDateTime>
#include <QFileInfo>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>

using nlohmann::json;

// The distro HDF5 library is not thread-safe: serialise every call.
static std::recursive_mutex& h5lock() {
    static std::recursive_mutex m;
    return m;
}

namespace {

struct H5Silence {
    H5Silence() { H5Eset_auto2(H5E_DEFAULT, nullptr, nullptr); }
};
static H5Silence g_silence;

// RAII wrapper for hid_t
struct Hid {
    hid_t id = -1;
    herr_t (*closer)(hid_t) = nullptr;
    Hid(hid_t i, herr_t (*c)(hid_t)) : id(i), closer(c) {}
    ~Hid() { if (id >= 0 && closer) closer(id); }
    Hid(const Hid&) = delete;
    Hid& operator=(const Hid&) = delete;
    operator hid_t() const { return id; }
    bool ok() const { return id >= 0; }
};

H5I_type_t objType(hid_t f, const std::string& path) {
    // Walk the path so missing intermediate links do not raise errors.
    std::string cur;
    size_t pos = 1;
    while (pos <= path.size()) {
        size_t nx = path.find('/', pos);
        cur = path.substr(0, nx);
        if (H5Lexists(f, cur.c_str(), H5P_DEFAULT) <= 0) return H5I_BADID;
        if (nx == std::string::npos) break;
        pos = nx + 1;
    }
    Hid o(H5Oopen(f, path.c_str(), H5P_DEFAULT), H5Oclose);
    if (!o.ok()) return H5I_BADID;
    return H5Iget_type(o);
}

std::vector<std::string> children(hid_t f, const std::string& path) {
    std::vector<std::string> out;
    if (objType(f, path) != H5I_GROUP) return out;
    Hid g(H5Gopen2(f, path.c_str(), H5P_DEFAULT), H5Gclose);
    H5G_info_t info;
    if (H5Gget_info(g, &info) < 0) return out;
    for (hsize_t i = 0; i < info.nlinks; ++i) {
        ssize_t n = H5Lget_name_by_idx(g, ".", H5_INDEX_NAME, H5_ITER_INC, i, nullptr, 0, H5P_DEFAULT);
        if (n <= 0) continue;
        std::string name(size_t(n) + 1, '\0');
        H5Lget_name_by_idx(g, ".", H5_INDEX_NAME, H5_ITER_INC, i, name.data(), name.size(), H5P_DEFAULT);
        name.resize(size_t(n));
        out.push_back(name);
    }
    return out;
}

std::string readString(hid_t f, const std::string& path) {
    if (objType(f, path) != H5I_DATASET) return {};
    Hid d(H5Dopen2(f, path.c_str(), H5P_DEFAULT), H5Dclose);
    Hid t(H5Dget_type(d), H5Tclose);
    Hid sp(H5Dget_space(d), H5Sclose);
    hssize_t n = H5Sget_simple_extent_npoints(sp);
    if (n <= 0) return {};
    if (H5Tget_class(t) == H5T_STRING) {
        if (H5Tis_variable_str(t) > 0) {
            Hid mt(H5Tcopy(H5T_C_S1), H5Tclose);
            H5Tset_size(mt, H5T_VARIABLE);
            std::vector<char*> buf(size_t(n), nullptr);
            if (H5Dread(d, mt, H5S_ALL, H5S_ALL, H5P_DEFAULT, buf.data()) < 0) return {};
            std::string s = buf[0] ? buf[0] : "";
#if H5_VERSION_GE(1, 12, 0)
            H5Treclaim(mt, sp, H5P_DEFAULT, buf.data());
#else
            H5Dvlen_reclaim(mt, sp, H5P_DEFAULT, buf.data());
#endif
            return s;
        }
        size_t sz = H5Tget_size(t);
        std::string s(sz * size_t(n), '\0');
        Hid mt(H5Tcopy(t), H5Tclose);
        H5Dread(d, mt, H5S_ALL, H5S_ALL, H5P_DEFAULT, s.data());
        s.resize(std::min(s.size(), sz));
        while (!s.empty() && s.back() == '\0') s.pop_back();
        return s;
    }
    // byte array
    std::string s(size_t(n), '\0');
    H5Dread(d, H5T_NATIVE_UCHAR, H5S_ALL, H5S_ALL, H5P_DEFAULT, s.data());
    while (!s.empty() && s.back() == '\0') s.pop_back();
    return s;
}

json parseJson(const std::string& s) {
    if (s.empty()) return json::object();
    try {
        return json::parse(s);
    } catch (...) {
        return json::object();
    }
}

// /<group>/Metadata is uint8 [N, frames]; the JSON of frame k is column k.
json readMetadata(hid_t f, const std::string& group, hsize_t frame = 0) {
    std::string path = group + "/Metadata";
    if (objType(f, path) != H5I_DATASET) return json::object();
    Hid d(H5Dopen2(f, path.c_str(), H5P_DEFAULT), H5Dclose);
    Hid sp(H5Dget_space(d), H5Sclose);
    int nd = H5Sget_simple_extent_ndims(sp);
    hsize_t dims[4] = {0, 0, 0, 0};
    H5Sget_simple_extent_dims(sp, dims, nullptr);
    std::string buf(size_t(dims[0]), '\0');
    if (nd == 2) {
        if (frame >= dims[1]) return json::object();
        hsize_t start[2] = {0, frame}, count[2] = {dims[0], 1};
        H5Sselect_hyperslab(sp, H5S_SELECT_SET, start, nullptr, count, nullptr);
        Hid ms(H5Screate_simple(1, &dims[0], nullptr), H5Sclose);
        H5Dread(d, H5T_NATIVE_UCHAR, ms, sp, H5P_DEFAULT, buf.data());
    } else {
        H5Dread(d, H5T_NATIVE_UCHAR, H5S_ALL, H5S_ALL, H5P_DEFAULT, buf.data());
    }
    while (!buf.empty() && buf.back() == '\0') buf.pop_back();
    return parseJson(buf);
}

const json* jget(const json& j, std::initializer_list<const char*> keys) {
    const json* cur = &j;
    for (const char* k : keys) {
        if (!cur->is_object()) return nullptr;
        auto it = cur->find(k);
        if (it == cur->end()) return nullptr;
        cur = &*it;
    }
    return cur;
}

QString jstr(const json& j, std::initializer_list<const char*> keys) {
    const json* v = jget(j, keys);
    if (!v) return {};
    if (v->is_string()) return QString::fromStdString(v->get<std::string>());
    if (v->is_number()) return QString::number(v->get<double>(), 'g', 10);
    return {};
}

double jnum(const json& j, std::initializer_list<const char*> keys, double def = NAN) {
    QString s = jstr(j, keys);
    bool ok = false;
    double v = s.toDouble(&ok);
    return ok ? v : def;
}

std::string lastComponent(const std::string& p) {
    auto i = p.find_last_of('/');
    return i == std::string::npos ? p : p.substr(i + 1);
}

int titlePriority(const QString& t) {
    static const QStringList order = {"HAADF", "DF4 SUM", "DF2", "DF4", "ADF", "BF", "ABF",
                                      "DF4-A", "DF4-B", "DF4-C", "DF4-D", "A-C", "B-D", "A - C", "B - D",
                                      "DPC", "iDPC", "dDPC", "Filtered iDPC", "Filtered dDPC"};
    int i = order.indexOf(t);
    if (i >= 0) return i;
    if (t.size() <= 2) return 100;  // element maps (Al, Cu, ...)
    return 50;
}

}  // namespace

// ============================================================================
VeloxEmd::~VeloxEmd() {
    std::lock_guard<std::recursive_mutex> l(h5lock());
    if (m_file >= 0) H5Fclose(hid_t(m_file));
}

QString VeloxEmd::fileName() const { return QFileInfo(m_path).fileName(); }

std::unique_ptr<VeloxEmd> VeloxEmd::open(const QString& path, QString* error) {
    std::lock_guard<std::recursive_mutex> l(h5lock());
    hid_t f = H5Fopen(QFile::encodeName(path).constData(), H5F_ACC_RDONLY, H5P_DEFAULT);
    if (f < 0) {
        if (error) *error = "Not a readable HDF5/EMD file.";
        return nullptr;
    }
    std::unique_ptr<VeloxEmd> e(new VeloxEmd);
    e->m_path = path;
    e->m_file = f;
    json ver = parseJson(readString(f, "/Version"));
    e->m_version = QString::fromStdString(ver.value("version", std::string("0"))).toInt();
    if (objType(f, "/Data") != H5I_GROUP) {
        if (error) *error = "No /Data group: not a Velox EMD file.";
        return nullptr;
    }
    e->scan();
    return e;
}

QImage VeloxEmd::readThumbnail(const QString& path) {
    std::lock_guard<std::recursive_mutex> l(h5lock());
    hid_t f = H5Fopen(QFile::encodeName(path).constData(), H5F_ACC_RDONLY, H5P_DEFAULT);
    if (f < 0) return {};
    QImage img;
    if (objType(f, "/Thumbnail.jpg") == H5I_DATASET) {
        std::string bytes = readString(f, "/Thumbnail.jpg");
        img.loadFromData(reinterpret_cast<const uchar*>(bytes.data()), int(bytes.size()));
    }
    H5Fclose(f);
    return img;
}

void VeloxEmd::scan() {
    hid_t f = hid_t(m_file);
    // ---- titles from Operations (Velox < 11) ----
    std::map<std::string, QString> opName;
    auto iDPCorDDPC = [](const json& j) {
        return j.value("integrationMode", std::string()) == "true" ? QString("iDPC") : QString("dDPC");
    };
    for (const std::string& type : children(f, "/Operations")) {
        std::string gp = "/Operations/" + type;
        if (objType(f, gp) != H5I_GROUP) continue;
        for (const std::string& id : children(f, gp)) {
            json j = parseJson(readString(f, gp + "/" + id));
            std::string dp = lastComponent(j.value("dataPath", std::string()));
            if (type == "CameraInputOperation") opName[dp] = QString::fromStdString(j.value("cameraName", std::string("Camera")));
            else if (type == "StemInputOperation") opName[dp] = QString::fromStdString(j.value("detector", std::string("STEM")));
            else if (type == "SurfaceReconstructionOperation") {
                QString n = iDPCorDDPC(j);
                if (j.contains("unfilteredDataPath")) opName[lastComponent(j["unfilteredDataPath"].get<std::string>())] = n;
                if (j.value("enableFilter", std::string()) == "true") n = "Filtered " + n;
                if (!dp.empty()) opName[dp] = n;
            } else if (type == "MathematicsOperation") {
                std::string idx;
                if (j.contains("outputs") && j["outputs"].is_array() && !j["outputs"].empty())
                    idx = j["outputs"][0].value("inputIndex", std::string());
                opName[dp] = idx == "0" ? "A-C" : idx == "1" ? "B-D" : "Math";
            } else if (type == "DpcOperation") opName[dp] = "DPC";
            else if (type == "IntegrationOperation") opName[dp] = "DCFI";
            else if (type == "FftOperation") opName[lastComponent(j.value("imageOutputPath", std::string()))] = "FFT";
        }
    }
    // ---- labels from displays (element maps etc.) ----
    std::map<std::string, QString> label;
    if (m_version >= 11) {
        for (const std::string& id : children(f, "/Displays/ImageDisplay")) {
            json j = parseJson(readString(f, "/Displays/ImageDisplay/" + id));
            if (!j.contains("data")) continue;
            json ref = parseJson(readString(f, j["data"].get<std::string>()));
            std::string dp = lastComponent(ref.value("dataPath", std::string()));
            if (!dp.empty()) label[dp] = QString::fromStdString(j.value("id", std::string()));
        }
    }
    for (const std::string& id : children(f, "/Presentation/Displays/ImageDisplay")) {
        json j = parseJson(readString(f, "/Presentation/Displays/ImageDisplay/" + id));
        std::string dp = lastComponent(j.value("dataPath", std::string()));
        const json* lab = jget(j, {"display", "label"});
        if (!dp.empty() && lab && lab->is_string() && !label.count(dp)) label[dp] = QString::fromStdString(lab->get<std::string>());
    }

    // ---- images ----
    for (const std::string& id : children(f, "/Data/Image")) {
        Signal s;
        s.kind = Signal::Image;
        s.path = "/Data/Image/" + id;
        std::string dpath = s.path + "/Data";
        if (objType(f, dpath) != H5I_DATASET) continue;
        Hid d(H5Dopen2(f, dpath.c_str(), H5P_DEFAULT), H5Dclose);
        Hid sp(H5Dget_space(d), H5Sclose);
        Hid t(H5Dget_type(d), H5Tclose);
        hsize_t dims[4] = {0, 0, 0, 0};
        int nd = H5Sget_simple_extent_ndims(sp);
        H5Sget_simple_extent_dims(sp, dims, nullptr);
        if (nd < 2) continue;
        s.height = int(dims[0]);
        s.width = int(dims[1]);
        s.frames = nd >= 3 ? int(dims[2]) : 1;
        s.complex = H5Tget_class(t) == H5T_COMPOUND;
        s.meta = readMetadata(f, s.path);
        QString t1;
        if (opName.count(id)) t1 = opName[id];
        if (t1.isEmpty()) t1 = jstr(s.meta, {"BinaryResult", "Detector"});
        if (label.count(id) && !label[id].isEmpty()) t1 = label[id];
        if (t1.isEmpty()) t1 = "Image";
        s.title = QUrl::fromPercentEncoding(t1.toUtf8());
        m_signals.push_back(std::move(s));
    }
    // ---- spectra ----
    for (const std::string& id : children(f, "/Data/Spectrum")) {
        Signal s;
        s.kind = Signal::Spectrum;
        s.path = "/Data/Spectrum/" + id;
        std::string dpath = s.path + "/Data";
        if (objType(f, dpath) != H5I_DATASET) continue;
        Hid d(H5Dopen2(f, dpath.c_str(), H5P_DEFAULT), H5Dclose);
        Hid sp(H5Dget_space(d), H5Sclose);
        hsize_t dims[4] = {0, 0, 0, 0};
        H5Sget_simple_extent_dims(sp, dims, nullptr);
        s.channels = int(dims[0]);
        s.meta = readMetadata(f, s.path);
        QString det = jstr(s.meta, {"BinaryResult", "Detector"});
        s.title = det.isEmpty() ? "EDX" : "EDX " + det;
        m_signals.push_back(std::move(s));
    }
    // ---- spectrum images (event streams) ----
    for (const std::string& id : children(f, "/Data/SpectrumStream")) {
        Signal s;
        s.kind = Signal::SpectrumImage;
        s.path = "/Data/SpectrumStream/" + id;
        json acq = parseJson(readString(f, s.path + "/AcquisitionSettings"));
        s.channels = QString::fromStdString(acq.value("bincount", std::string("4096"))).toInt();
        s.meta = readMetadata(f, s.path);
        QString det = jstr(s.meta, {"BinaryResult", "Detector"});
        s.title = "EDX SI " + det;
        m_signals.push_back(std::move(s));
    }
    std::stable_sort(m_signals.begin(), m_signals.end(), [](const Signal& a, const Signal& b) {
        if (a.kind != b.kind) return a.kind < b.kind;
        if (a.kind == Signal::Image) return titlePriority(a.title) < titlePriority(b.title);
        return a.title < b.title;
    });
}

// Fast path for one frame of a movie stored as [h, w, frames] with chunks (cy, w, 1) and no filters:
// HDF5's own hyperslab read walks such a selection element by element (≈ 0.4 s per 2048² frame);
// reading the raw chunks directly is ~50× faster.
static bool readFrameDirect(hid_t d, int width, int height, int frame, std::vector<float>& out) {
    Hid pl(H5Dget_create_plist(d), H5Pclose);
    if (H5Pget_layout(pl) != H5D_CHUNKED || H5Pget_nfilters(pl) != 0) return false;
    hsize_t ch[3] = {0, 0, 0};
    if (H5Pget_chunk(pl, 3, ch) != 3 || ch[2] != 1 || ch[1] != hsize_t(width) || ch[0] == 0) return false;
    Hid ft(H5Dget_type(d), H5Tclose);
    const H5T_class_t cls = H5Tget_class(ft);
    const size_t sz = H5Tget_size(ft);
    const bool sgn = cls == H5T_INTEGER && H5Tget_sign(ft) == H5T_SGN_2;
    if (!((cls == H5T_INTEGER && (sz == 1 || sz == 2 || sz == 4)) || (cls == H5T_FLOAT && (sz == 4 || sz == 8)))) return false;
    if (H5Tget_order(ft) != H5T_ORDER_LE) return false;
    out.assign(size_t(width) * height, 0.f);
    std::vector<unsigned char> buf(size_t(ch[0]) * width * sz);
    for (hsize_t y0 = 0; y0 < hsize_t(height); y0 += ch[0]) {
        hsize_t off[3] = {y0, 0, hsize_t(frame)};
        uint32_t filt = 0;
#if H5_VERS_MAJOR >= 2   // HDF5 2.x (e.g. Homebrew): H5Dread_chunk2 takes the buffer size (in/out)
        size_t bufSize = buf.size();
        if (H5Dread_chunk(d, H5P_DEFAULT, off, &filt, buf.data(), &bufSize) < 0) return false;
#else
        if (H5Dread_chunk(d, H5P_DEFAULT, off, &filt, buf.data()) < 0) return false;
#endif
        const size_t rows = std::min<size_t>(ch[0], size_t(height) - y0), n = rows * width;
        float* o = out.data() + y0 * width;
        const unsigned char* b = buf.data();
        if (cls == H5T_FLOAT && sz == 4) std::memcpy(o, b, n * 4);
        else if (cls == H5T_FLOAT) for (size_t i = 0; i < n; ++i) { double v; std::memcpy(&v, b + 8 * i, 8); o[i] = float(v); }
        else if (sz == 2) for (size_t i = 0; i < n; ++i) { uint16_t v; std::memcpy(&v, b + 2 * i, 2); o[i] = sgn ? float(int16_t(v)) : float(v); }
        else if (sz == 4) for (size_t i = 0; i < n; ++i) { uint32_t v; std::memcpy(&v, b + 4 * i, 4); o[i] = sgn ? float(int32_t(v)) : float(v); }
        else for (size_t i = 0; i < n; ++i) o[i] = sgn ? float(int8_t(b[i])) : float(b[i]);
    }
    return true;
}

ImagePtr VeloxEmd::loadImage(int index, int frame) const {
    if (index < 0 || index >= int(m_signals.size())) return nullptr;
    const Signal& s = m_signals[size_t(index)];
    if (s.kind != Signal::Image) return nullptr;
    std::lock_guard<std::recursive_mutex> l(h5lock());
    hid_t f = hid_t(m_file);
    Hid d(H5Dopen2(f, (s.path + "/Data").c_str(), H5P_DEFAULT), H5Dclose);
    if (!d.ok()) return nullptr;
    Hid fsp(H5Dget_space(d), H5Sclose);
    Hid ft(H5Dget_type(d), H5Tclose);
    int nd = H5Sget_simple_extent_ndims(fsp);
    const size_t n = size_t(s.width) * s.height;

    auto img = std::make_shared<ImageData>();
    img->width = s.width;
    img->height = s.height;
    img->px.assign(n, 0.f);
    if (s.complex) img->im.assign(n, 0.f);

    Hid ms(H5Screate_simple(1, std::array<hsize_t, 1>{hsize_t(n)}.data(), nullptr), H5Sclose);
    hid_t memType = H5T_NATIVE_FLOAT;
    Hid ctype(-1, H5Tclose);
    if (s.complex) {
        ctype.id = H5Tcreate(H5T_COMPOUND, 2 * sizeof(float));
        char* n0 = H5Tget_member_name(ft, 0);
        char* n1 = H5Tget_member_name(ft, 1);
        H5Tinsert(ctype, n0, 0, H5T_NATIVE_FLOAT);
        H5Tinsert(ctype, n1, sizeof(float), H5T_NATIVE_FLOAT);
        H5free_memory(n0);
        H5free_memory(n1);
        memType = ctype;
    }
    std::vector<float> buf(s.complex ? 2 * n : n);
    int f0 = frame < 0 ? 0 : std::min(frame, s.frames - 1);
    int f1 = frame < 0 ? s.frames - 1 : f0;
    std::vector<float> direct;
    for (int fr = f0; fr <= f1; ++fr) {
        if (nd == 3 && !s.complex && readFrameDirect(d, s.width, s.height, fr, direct)) {
            for (size_t i = 0; i < n; ++i) img->px[i] += direct[i];
            continue;
        }
        if (nd >= 3) {
            hsize_t start[3] = {0, 0, hsize_t(fr)};
            hsize_t count[3] = {hsize_t(s.height), hsize_t(s.width), 1};
            H5Sselect_hyperslab(fsp, H5S_SELECT_SET, start, nullptr, count, nullptr);
        } else {
            H5Sselect_all(fsp);
        }
        if (H5Dread(d, memType, ms, fsp, H5P_DEFAULT, buf.data()) < 0) return nullptr;
        if (s.complex) {
            for (size_t i = 0; i < n; ++i) {
                img->px[i] += buf[2 * i];
                img->im[i] += buf[2 * i + 1];
            }
        } else {
            for (size_t i = 0; i < n; ++i) img->px[i] += buf[i];
        }
    }
    if (f1 > f0) {
        float k = 1.f / float(f1 - f0 + 1);
        for (auto& v : img->px) v *= k;
        for (auto& v : img->im) v *= k;
    }
    QString unit = jstr(s.meta, {"BinaryResult", "PixelUnitX"});
    double pw = jnum(s.meta, {"BinaryResult", "PixelSize", "width"}, 0);
    double ph = jnum(s.meta, {"BinaryResult", "PixelSize", "height"}, pw);
    img->reciprocal = unit.startsWith("1/");
    img->scaleX = (unit == "m" || unit == "1/m") ? pw : 0;
    img->scaleY = (unit == "m" || unit == "1/m") ? ph : 0;
    img->title = s.title;
    img->source = fileName();
    img->properties = describe(s.meta, s);
    img->meta = std::make_shared<const json>(s.meta);
    return img;
}

SpectrumPtr VeloxEmd::loadSpectrum(int index) const {
    if (index < 0 || index >= int(m_signals.size())) return nullptr;
    const Signal& s = m_signals[size_t(index)];
    if (s.kind != Signal::Spectrum) return nullptr;
    std::lock_guard<std::recursive_mutex> l(h5lock());
    Hid d(H5Dopen2(hid_t(m_file), (s.path + "/Data").c_str(), H5P_DEFAULT), H5Dclose);
    if (!d.ok()) return nullptr;
    auto sp = std::make_shared<SpectrumData>();
    sp->counts.resize(size_t(s.channels));
    if (H5Dread(d, H5T_NATIVE_DOUBLE, H5S_ALL, H5S_ALL, H5P_DEFAULT, sp->counts.data()) < 0) return nullptr;
    QString det = jstr(s.meta, {"BinaryResult", "Detector"});
    sp->dispersion = 0.005;
    sp->offset = 0;
    if (const json* dets = jget(s.meta, {"Detectors"}); dets && dets->is_object()) {
        for (auto& [k, v] : dets->items()) {
            QString name = QString::fromStdString(v.value("DetectorName", std::string()));
            if (!det.isEmpty() && name.contains(det)) {
                sp->dispersion = QString::fromStdString(v.value("Dispersion", std::string("5"))).toDouble() / 1000.0;
                sp->offset = QString::fromStdString(v.value("OffsetEnergy", std::string("0"))).toDouble() / 1000.0;
                break;
            }
        }
    }
    sp->title = s.title;
    sp->source = fileName();
    sp->properties = describe(s.meta, s);
    sp->meta = std::make_shared<const json>(s.meta);
    return sp;
}

SpectrumPtr VeloxEmd::sumOfSpectra() const {
    SpectrumPtr sum;
    int n = 0;
    for (int i = 0; i < int(m_signals.size()); ++i) {
        if (m_signals[size_t(i)].kind != Signal::Spectrum) continue;
        auto s = loadSpectrum(i);
        if (!s) continue;
        if (!sum) {
            sum = std::make_shared<SpectrumData>(*s);
        } else if (s->counts.size() == sum->counts.size()) {
            for (size_t c = 0; c < s->counts.size(); ++c) sum->counts[c] += s->counts[c];
        }
        ++n;
    }
    if (sum && n > 1) {
        sum->title = QString("EDX sum (%1 detectors)").arg(n);
        sum->properties.prepend({"Detectors summed", QString::number(n)});
    }
    return sum;
}

QList<QPair<QString, QString>> VeloxEmd::describe(const json& m, const Signal& s) {
    QList<QPair<QString, QString>> p;
    auto add = [&](const QString& k, const QString& v) { if (!v.isEmpty()) p.append({k, v}); };
    auto section = [&](const QString& name) { p.append({"§" + name, QString()}); };

    section(s.kind == Signal::Image ? "Image " + s.title : s.title);
    if (s.kind == Signal::Image) {
        add("Image size", QString("%1 × %2").arg(s.width).arg(s.height));
        if (s.frames > 1) add("Frames", QString::number(s.frames));
        double pw = jnum(m, {"BinaryResult", "PixelSize", "width"}, 0);
        QString unit = jstr(m, {"BinaryResult", "PixelUnitX"});
        if (pw > 0 && unit == "m") {
            add("Pixel size", Units::formatLength(pw, 4));
            add("Field of view", Units::formatLength(pw * s.width, 4));
        }
    } else {
        add("Channels", QString::number(s.channels));
    }

    section("Microscope");
    add("Instrument", jstr(m, {"Instrument", "InstrumentModel"}));
    double kv = jnum(m, {"Optics", "AccelerationVoltage"});
    if (std::isfinite(kv)) add("High tension", QString::number(kv / 1000.0, 'f', 0) + " kV");
    double mag = jnum(m, {"CustomProperties", "StemMagnification", "value"});
    if (std::isfinite(mag)) add("Magnification", QString::number(mag, 'f', 0) + " ×");
    QString om = jstr(m, {"Optics", "OperatingMode"});
    if (!om.isEmpty()) add("Mode", om == "2" ? "STEM" : om == "1" ? "TEM" : om);
    add("Spot size", jstr(m, {"Optics", "SpotIndex"}));
    double conv = jnum(m, {"Optics", "BeamConvergence"});
    if (std::isfinite(conv) && conv > 0) add("Convergence angle", QString::number(conv * 1000, 'f', 1) + " mrad");
    double cl = jnum(m, {"Optics", "CameraLength"});
    if (std::isfinite(cl) && cl > 0) add("Camera length", QString::number(cl * 1000, 'f', 0) + " mm");
    double cur = jnum(m, {"Optics", "LastMeasuredScreenCurrent"});
    if (std::isfinite(cur) && cur > 0) add("Beam current", QString::number(cur * 1e12, 'f', 1) + " pA");
    double df = jnum(m, {"Optics", "Defocus"});
    if (std::isfinite(df)) add("Defocus", Units::formatLength(df, 3));

    section("Acquisition");
    double t = jnum(m, {"Acquisition", "AcquisitionStartDatetime", "DateTime"});
    if (std::isfinite(t) && t > 0)
        add("Acquisition start", QDateTime::fromSecsSinceEpoch(qint64(t)).toString("yyyy-MM-dd HH:mm:ss"));
    double dw = jnum(m, {"Scan", "DwellTime"});
    if (std::isfinite(dw)) add("Dwell time", Units::formatTime(dw));
    double ft = jnum(m, {"Scan", "FrameTime"});
    if (std::isfinite(ft)) add("Frame time", Units::formatTime(ft));
    double rot = jnum(m, {"Scan", "ScanRotation"});
    if (std::isfinite(rot)) add("Scan rotation", QString::number(rot * 180 / M_PI, 'f', 1) + "°");

    // detector
    QString det = jstr(m, {"BinaryResult", "Detector"});
    if (const json* dets = jget(m, {"Detectors"}); dets && dets->is_object() && !det.isEmpty()) {
        for (auto& [k, v] : dets->items()) {
            if (QString::fromStdString(v.value("DetectorName", std::string())) != det) continue;
            section("Detector " + det);
            if (const json* r = jget(v, {"CollectionAngleRange"})) {
                double b = jnum(*r, {"begin"}), e = jnum(*r, {"end"});
                if (std::isfinite(b) && std::isfinite(e))
                    add("Collection angles", QString("%1 – %2 mrad").arg(b * 1000, 0, 'f', 1).arg(e * 1000, 0, 'f', 1));
            }
            add("Gain", jstr(v, {"Gain"}).left(6));
            if (v.contains("LiveTime")) add("Live time", Units::formatTime(jnum(v, {"LiveTime"})));
            if (v.contains("RealTime")) add("Real time", Units::formatTime(jnum(v, {"RealTime"})));
            if (v.contains("InputCountRate")) add("Input count rate", jstr(v, {"InputCountRate"}) + " cps");
            break;
        }
    }

    section("Stage");
    double sx = jnum(m, {"Stage", "Position", "x"}), sy = jnum(m, {"Stage", "Position", "y"}), sz = jnum(m, {"Stage", "Position", "z"});
    if (std::isfinite(sx)) add("Position x, y, z", QString(QString::fromUtf8("%1, %2, %3 µm")).arg(sx * 1e6, 0, 'f', 2).arg(sy * 1e6, 0, 'f', 2).arg(sz * 1e6, 0, 'f', 2));
    double a = jnum(m, {"Stage", "AlphaTilt"}), b = jnum(m, {"Stage", "BetaTilt"});
    if (std::isfinite(a)) add("Tilt α, β", QString("%1°, %2°").arg(a * 180 / M_PI, 0, 'f', 2).arg(b * 180 / M_PI, 0, 'f', 2));
    add("Holder", jstr(m, {"Stage", "HolderType"}));

    section("Sample");
    add("Sample", jstr(m, {"Sample", "SampleId"}));
    add("Operator", jstr(m, {"Core", "UserId"}));
    return p;
}

bool VeloxEmd::hasSpectrumImage() const {
    for (const auto& s : m_signals) if (s.kind == Signal::SpectrumImage) return true;
    return false;
}

QStringList VeloxEmd::savedMapElements() const {
    QStringList out;
    for (const auto& s : m_signals)
        if (s.kind == Signal::Image && s.title.size() <= 2 && Xray::zOf(s.title) > 0 && s.frames == 1 && !out.contains(s.title)) out << s.title;
    return out;
}

EdsPtr VeloxEmd::loadEdsStreams(QString* error) const {
    std::lock_guard<std::recursive_mutex> l(h5lock());
    hid_t f = hid_t(m_file);
    auto e = std::make_shared<EdsStreams>();
    for (const auto& s : m_signals) {
        if (s.kind != Signal::SpectrumImage) continue;
        json acq = parseJson(readString(f, s.path + "/AcquisitionSettings"));
        if (e->width == 0) {
            const json* r = jget(acq, {"RasterScanDefinition"});
            e->width = r ? QString::fromStdString(r->value("Width", std::string("0"))).toInt() : 0;
            e->height = r ? QString::fromStdString(r->value("Height", std::string("0"))).toInt() : 0;
            if (e->width == 0) {
                e->width = int(jnum(s.meta, {"Scan", "ScanSize", "width"}, 0));
                e->height = int(jnum(s.meta, {"Scan", "ScanSize", "height"}, 0));
            }
            e->channels = s.channels > 0 ? s.channels : 4096;
            QString unit = jstr(s.meta, {"BinaryResult", "PixelUnitX"});
            if (unit == "m") {
                e->scaleX = jnum(s.meta, {"BinaryResult", "PixelSize", "width"}, 0);
                e->scaleY = jnum(s.meta, {"BinaryResult", "PixelSize", "height"}, e->scaleX);
            }
            QString det = jstr(s.meta, {"BinaryResult", "Detector"});
            if (const json* dets = jget(s.meta, {"Detectors"}); dets && dets->is_object())
                for (auto& [k, v] : dets->items())
                    if (!det.isEmpty() && QString::fromStdString(v.value("DetectorName", std::string())).contains(det)) {
                        e->dispersion = QString::fromStdString(v.value("Dispersion", std::string("5"))).toDouble() / 1000.0;
                        e->offset = QString::fromStdString(v.value("OffsetEnergy", std::string("0"))).toDouble() / 1000.0;
                    }
            double kv = jnum(s.meta, {"Optics", "AccelerationVoltage"}, 200000);
            e->e0 = kv > 1000 ? kv / 1000.0 : 200.0;
            e->properties = describe(s.meta, s);
            e->meta = std::make_shared<const json>(s.meta);
        }
        // event stream
        Hid d(H5Dopen2(f, (s.path + "/Data").c_str(), H5P_DEFAULT), H5Dclose);
        if (!d.ok()) continue;
        Hid sp(H5Dget_space(d), H5Sclose);
        hsize_t dims[2] = {0, 0};
        H5Sget_simple_extent_dims(sp, dims, nullptr);
        std::vector<uint16_t> data(static_cast<size_t>(dims[0]));
        if (H5Dread(d, H5T_NATIVE_UINT16, H5S_ALL, H5S_ALL, H5P_DEFAULT, data.data()) < 0) continue;
        std::vector<uint64_t> fs;
        if (objType(f, s.path + "/FrameLocationTable") == H5I_DATASET) {
            Hid t(H5Dopen2(f, (s.path + "/FrameLocationTable").c_str(), H5P_DEFAULT), H5Dclose);
            Hid ts(H5Dget_space(t), H5Sclose);
            hsize_t td[2] = {0, 0};
            H5Sget_simple_extent_dims(ts, td, nullptr);
            fs.resize(size_t(td[0]));
            H5Dread(t, H5T_NATIVE_UINT64, H5S_ALL, H5S_ALL, H5P_DEFAULT, fs.data());
        }
        if (fs.empty()) {  // derive frame starts by counting pixel separators
            const size_t npx = size_t(e->width) * e->height;
            size_t pix = 0;
            fs.push_back(0);
            for (size_t i = 0; i < data.size(); ++i)
                if (data[i] == 65535 && ++pix == npx) { pix = 0; if (i + 1 < data.size()) fs.push_back(i + 1); }
        }
        e->frames = std::max(e->frames, int(fs.size()));
        e->data.push_back(std::move(data));
        e->frameStart.push_back(std::move(fs));
        e->detectors << jstr(s.meta, {"BinaryResult", "Detector"});
    }
    if (e->data.empty() || e->width <= 0) {
        if (error) *error = "No readable EDX spectrum stream.";
        return nullptr;
    }
    e->properties.prepend({"Detector segments", e->detectors.join(", ")});
    e->properties.prepend({"Frames", QString::number(e->frames)});
    e->properties.prepend({"Spectrum image", QString("%1 × %2 px × %3 ch").arg(e->width).arg(e->height).arg(e->channels)});
    e->properties.prepend({"§EDX spectrum image", ""});
    return e;
}

nlohmann::json VeloxEmd::frameMetadata(int index, int frame) const {
    if (index < 0 || index >= int(m_signals.size())) return nlohmann::json::object();
    std::lock_guard<std::recursive_mutex> l(h5lock());
    return readMetadata(hid_t(m_file), m_signals[size_t(index)].path, hsize_t(frame));
}
