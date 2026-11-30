// Command-line checks of the 4D-STEM core: --fourdtest data.blo [phase.cif …]
// env FD_OUT (PNG folder), FD_THR (peak threshold), FD_STEP (template step, deg), FD_CAL (override 1/Å per px),
// FD_SUB (only every n-th scan row for the full-scan steps, quick runs).
#include "core/Colormaps.h"
#include "core/FourD.h"
#include "core/FourDAcom.h"
#include "io/Export.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QTextStream>
#include <QFile>
#include <cmath>
#include <atomic>
#include <cstdio>

namespace {
QImage gray(const std::vector<float>& v, int w, int h, bool logScale, double loPct = 0.5, double hiPct = 99.5) {
    std::vector<float> t(v);
    if (logScale)
        for (auto& x : t) x = std::log1p(std::max(0.f, x));
    std::vector<float> s(t);
    std::sort(s.begin(), s.end());
    const float lo = s[size_t(loPct / 100 * (s.size() - 1))], hi = s[size_t(hiPct / 100 * (s.size() - 1))];
    QImage img(w, h, QImage::Format_Grayscale8);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float q = (t[size_t(y) * w + x] - lo) / std::max(1e-12f, hi - lo);
            img.scanLine(y)[x] = uchar(std::clamp(q, 0.f, 1.f) * 255);
        }
    return img;
}
QImage diverging(const std::vector<float>& v, const std::vector<uint8_t>& valid, int w, int h, double range) {
    const unsigned char* lut = Colormaps::table(Colormaps::indexOf("RdBu (diverging)"));
    QImage img(w, h, QImage::Format_RGB32);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const size_t i = size_t(y) * w + x;
            if (!valid[i]) { img.setPixel(x, y, qRgb(0, 0, 0)); continue; }
            const int k = std::clamp(int((v[i] / range * 0.5 + 0.5) * 255), 0, 255);
            img.setPixel(x, y, qRgb(lut[3 * k], lut[3 * k + 1], lut[3 * k + 2]));
        }
    return img;
}
double stdOf(const std::vector<float>& v, const std::vector<uint8_t>& ok) {
    double s = 0, s2 = 0;
    int n = 0;
    for (size_t i = 0; i < v.size(); ++i)
        if (ok[i]) s += v[i], s2 += double(v[i]) * v[i], ++n;
    if (n < 2) return 0;
    const double m = s / n;
    return std::sqrt(std::max(0.0, s2 / n - m * m));
}
}  // namespace

// Synthetic check: simulated patterns of known phase / zone / rotation (with calibration error, position noise,
// missing and extra spots) must be recovered. Args: CIF files.
static int acomSynth(const QStringList& cifs) {
    std::vector<Acom::Phase> phases;
    for (const QString& f : cifs) {
        QString err;
        auto c = Cryst::loadCif(f, &err);
        if (!c) continue;
        Acom::Phase ph;
        ph.name = c->formula;
        ph.crystal = *c;
        phases.push_back(ph);
    }
    Acom::BankParams bp;
    QElapsedTimer tm;
    tm.start();
    Acom::Bank bank = Acom::buildBank(phases, bp);
    std::printf("bank %zu templates (%.2f s)\n", bank.t.size(), tm.elapsed() / 1000.0);
    uint32_t seed = 12345;
    auto rnd = [&] { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / double(1 << 24); };
    int okPhase = 0, okZone = 0, okAng = 0, n = 0;
    const int uvw[][3] = {{0, 0, 1}, {0, 1, 1}, {1, 1, 1}, {1, 1, 2}, {1, 2, 3}, {2, 3, 3}, {0, 1, 2}, {1, 0, 0}};
    for (size_t p = 0; p < bank.phases.size(); ++p)
        for (const auto& z : uvw) {
            const Acom::Phase& ph = bank.phases[p];
            const Cryst::V3 dir = ph.crystal.rvec(z[0], z[1], z[2]);
            Acom::Bank one = bank;
            one.t = {Acom::makeTemplate(ph, int(p), dir, bp)};
            if (one.t[0].spots.size() < 4) continue;
            Acom::Match truth;
            truth.tmpl = 0, truth.phase = int(p), truth.angle = float(360 * rnd());
            const double cal = 0.0103, cx = 256, cy = 256, calErr = 1.01;
            auto sim = Acom::simulate(one, truth, cx, cy, cal * calErr);
            std::vector<FourD::Peak> pk{{float(cx), float(cy), 1e6f}};
            for (const auto& s : sim) {
                if (rnd() < 0.15) continue;  // missing spots
                pk.push_back({float(s.x + (rnd() - 0.5) * 1.5), float(s.y + (rnd() - 0.5) * 1.5), float(1000 * s.w * s.w * (0.5 + rnd()))});
            }
            for (int k = 0; k < 4; ++k) pk.push_back({float(cx + (rnd() - 0.5) * 200), float(cy + (rnd() - 0.5) * 200), 30.f});  // extra spots
            const auto sp = Acom::toSpots(pk.data(), int(pk.size()), cx, cy, cal, bp.gmax);
            const Acom::Match m = Acom::matchSpots(bank, sp, Acom::MatchParams());
            ++n;
            const bool phOk = m.phase == int(p);
            // zone: angle between found and true direction modulo the Laue group
            double best = 180;
            if (m.tmpl >= 0 && phOk)
                for (const auto& R : ph.laue) {
                    const Cryst::V3 a = bank.t[size_t(m.tmpl)].dir;
                    const Cryst::V3 r{R[0] * a.x + R[1] * a.y + R[2] * a.z, R[3] * a.x + R[4] * a.y + R[5] * a.z, R[6] * a.x + R[7] * a.y + R[8] * a.z};
                    const Cryst::V3 u = dir * (1 / Cryst::norm(dir));
                    best = std::min(best, std::acos(std::clamp(Cryst::dot(r, u), -1.0, 1.0)) * 180 / M_PI);
                }
            const bool zOk = best < 2.5;
            okPhase += phOk, okZone += zOk;
            // in-plane angle: compare simulated spot positions of found vs truth (symmetry-independent)
            double err = 0;
            if (m.tmpl >= 0) {
                auto s1 = Acom::simulate(bank, m, cx, cy, cal);
                int cnt = 0;
                for (const auto& a : sim) {
                    double d = 1e9;
                    for (const auto& b : s1) d = std::min(d, std::hypot(a.x - b.x, a.y - b.y));
                    if (a.w > 0.3) err += d, ++cnt;
                }
                err = cnt ? err / cnt : 99;
            }
            okAng += err < 3.0;
            std::printf("  %-10s [%d %d %d] rot %5.1f → %-10s %-10s rot %5.1f score %.2f rel %.2f  zone err %.1f°  spot err %.1f px\n", qPrintable(ph.name), z[0], z[1], z[2],
                        truth.angle, m.phase >= 0 ? qPrintable(bank.phases[size_t(m.phase)].name) : "-",
                        m.tmpl >= 0 ? qPrintable(Acom::zoneString(bank.phases[size_t(m.phase)].crystal, bank.t[size_t(m.tmpl)].dir)) : "-", m.angle, m.score,
                        m.reliability(), best, err);
        }
    std::printf("phase %d/%d, zone %d/%d, spots (in-plane) %d/%d\n", okPhase, n, okZone, n, okAng, n);
    return 0;
}

namespace Acom { extern std::atomic<long long>* g_evalCount; }

int fourDTest(const QStringList& args) {
    if (args.isEmpty()) return 2;
    if (args[0] == "synth") return acomSynth(args.mid(1));
    const QString out = qEnvironmentVariable("FD_OUT", QDir::tempPath());
    QDir().mkpath(out);
    QString err;
    QElapsedTimer tm;
    tm.start();
    auto ds = FourD::Dataset::open(args[0], &err);
    if (!ds) {
        std::printf("open failed: %s\n", qPrintable(err));
        return 1;
    }
    if (qEnvironmentVariableIsSet("FD_CAL")) ds->dpCal = qEnvironmentVariable("FD_CAL").toDouble();
    if (qEnvironmentVariableIsSet("FD_KV")) ds->energyKeV = qEnvironmentVariable("FD_KV").toDouble();         // files without metadata (.mib)
    if (qEnvironmentVariableIsSet("FD_PREC")) ds->precessionDeg = qEnvironmentVariable("FD_PREC").toDouble();
    std::printf("%s: scan %d×%d (%d patterns), DP %d×%d, %d-bit, step %.3g nm, cal %.6g 1/Å/px, %.0f keV, precession %.2g°\n",
                qPrintable(QFileInfo(args[0]).fileName()), ds->scanW, ds->scanH, ds->frames, ds->dpW, ds->dpH, 8 * ds->bytesPerPixel,
                ds->scanStepNm, ds->dpCal, ds->energyKeV, ds->precessionDeg);
    if (qEnvironmentVariableIsSet("FD_DUMP")) {  // FD_DUMP=i,j,…: raw counts of those patterns as float32 → FD_OUT/fd_frame_<i>.f32
        std::vector<float> buf(size_t(ds->dpW) * ds->dpH);
        for (const QString& s : qEnvironmentVariable("FD_DUMP").split(',', Qt::SkipEmptyParts)) {
            const int i = s.toInt();
            if (i < 0 || i >= ds->frames) continue;
            ds->frameFloat(i, buf.data());
            QFile f(out + QString("/fd_frame_%1.f32").arg(i));
            if (f.open(QIODevice::WriteOnly)) f.write(reinterpret_cast<const char*>(buf.data()), qint64(buf.size() * sizeof(float)));
        }
    }
    FourD::Job job;
    {
        tm.restart();
        const int w2 = FourD::detectRepeatedLines(*ds);
        std::printf("repeated lines: %s (%.2f s)\n", w2 ? qPrintable(QString("yes, line width %1").arg(w2)) : "no", tm.elapsed() / 1000.0);
        if (w2 && qEnvironmentVariable("FD_LAYOUT") != "header") {
            ds->setLayout(w2, ds->scanH, ds->scanW, &err);
            std::printf("layout: %d × %d, row stride %d\n", ds->scanW, ds->scanH, ds->rowStride);
        }
    }
    tm.restart();
    FourD::Stats st = FourD::computeStats(*ds, &job);
    int nb = 0;
    for (auto b : st.bad) nb += b != 0;
    std::printf("stats: %.1f s; bad pixels %d (fixes %zu); direct beam (%.2f, %.2f) r=%.1f px\n", tm.elapsed() / 1000.0, nb, st.fixes.size(),
                st.cx, st.cy, st.bfRadius);
    gray(st.mean, ds->dpW, ds->dpH, true).save(out + "/fd_mean.png");
    gray(st.max, ds->dpW, ds->dpH, true).save(out + "/fd_max.png");
    // virtual images
    const int W = ds->scanW, H = ds->scanH;
    tm.restart();
    auto bf = FourD::virtualImage(*ds, FourD::maskPixels(ds->dpW, ds->dpH, {{st.cx, st.cy, 0, st.bfRadius * 1.2}}, st.bad), &job);
    std::printf("VBF: %.2f s\n", tm.elapsed() / 1000.0);
    tm.restart();
    auto adf = FourD::virtualImage(*ds, FourD::maskPixels(ds->dpW, ds->dpH, {{st.cx, st.cy, st.bfRadius * 3, 240}}, st.bad), &job);
    std::printf("VADF: %.2f s\n", tm.elapsed() / 1000.0);
    const double drop = FourD::dropoutFraction(st.total);
    std::printf("drop-out patterns: %.2f%%\n", 100 * drop);
    if (drop > 0.002) {
        const auto dm = FourD::dropoutMask(st.total, W, H);
        FourD::fillMasked(bf, dm, W, H);
        FourD::fillMasked(adf, dm, W, H);
    }
    gray(bf, W, H, false).save(out + "/fd_vbf.png");
    gray(adf, W, H, false).save(out + "/fd_vadf.png");
    // peaks on the mean pattern + lattice
    FourD::PeakParams pp;
    if (qEnvironmentVariableIsSet("FD_THR")) pp.threshold = qEnvironmentVariable("FD_THR").toDouble();
    FourD::PeakParams pm = pp;
    pm.countScale = ds->frames;
    pm.maxPeaks = 120;
    auto mp = FourD::findPeaks(st.mean.data(), ds->dpW, ds->dpH, pm);
    std::printf("mean pattern: %zu peaks\n", mp.size());
    FourD::Lattice L;
    int nidx = 0;
    if (FourD::findLattice(mp, st.cx, st.cy, &L, &nidx)) {
        const double g1 = std::hypot(L.g1x, L.g1y) * ds->dpCal, g2 = std::hypot(L.g2x, L.g2y) * ds->dpCal;
        const double ang = std::acos((L.g1x * L.g2x + L.g1y * L.g2y) / (std::hypot(L.g1x, L.g1y) * std::hypot(L.g2x, L.g2y))) * 180 / M_PI;
        std::printf("lattice: origin (%.2f, %.2f); g1 (%.2f, %.2f) px = %.4f 1/Å (d %.4f Å); g2 (%.2f, %.2f) px = %.4f 1/Å (d %.4f Å); angle %.2f°; indexed %d\n",
                    L.ox, L.oy, L.g1x, L.g1y, g1, 1 / g1, L.g2x, L.g2y, g2, 1 / g2, ang, nidx);
    } else {
        std::printf("lattice: not found\n");
    }
    {
        QImage m = gray(st.mean, ds->dpW, ds->dpH, true).convertToFormat(QImage::Format_RGB32);
        QPainter p(&m);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor(255, 80, 80), 1));
        for (auto& q : mp) p.drawEllipse(QPointF(q.x, q.y), 5, 5);
        if (L.valid()) {
            p.setPen(QPen(QColor(80, 255, 80), 2));
            p.drawLine(QPointF(L.ox, L.oy), QPointF(L.ox + L.g1x, L.oy + L.g1y));
            p.setPen(QPen(QColor(80, 160, 255), 2));
            p.drawLine(QPointF(L.ox, L.oy), QPointF(L.ox + L.g2x, L.oy + L.g2y));
        }
        p.end();
        m.save(out + "/fd_mean_peaks.png");
    }
    if (qEnvironmentVariableIsSet("FD_SCREEN")) {  // score every CIF (one at a time) against the mean pattern, calibration free ±25 %
        double bx, by;
        FourD::directBeam(mp.data(), int(mp.size()), st.cx, st.cy, 15, &bx, &by);
        QList<QPair<double, QString>> res;
        for (int i = 1; i < args.size(); ++i) {
            auto c = Cryst::loadCif(args[i], &err);
            if (!c) continue;
            Acom::Phase ph;
            ph.name = c->name;
            ph.crystal = *c;
            Acom::BankParams bp;
            bp.precessionDeg = ds->precessionDeg;
            bp.wavelength = ds->wavelengthA();
            Acom::Bank b = Acom::buildBank({ph}, bp);
            Acom::Match m;
            const double cal = Acom::calibrate(b, mp, bx, by, ds->dpCal, 0.25, Acom::MatchParams(), &m);
            res.append({m.score, QString("%1 %2 (%3)  cal %4%  %5").arg(m.score, 0, 'f', 3).arg(c->formula, -14).arg(QFileInfo(args[i]).fileName())
                                   .arg(100 * (cal / ds->dpCal - 1), 0, 'f', 1).arg(m.tmpl >= 0 ? Acom::zoneString(c.value(), b.t[size_t(m.tmpl)].dir) : "")});
        }
        std::sort(res.begin(), res.end(), [](auto& a, auto& b) { return a.first > b.first; });
        for (auto& r : res) std::printf("  %s\n", qPrintable(r.second));
        return 0;
    }
    if (qEnvironmentVariableIsSet("FD_RESID") && L.valid()) {
        // spots not on the matrix lattice (mean pattern, or the mean of FD_REGION=x,y,w,h) screened against the CIFs
        std::vector<float> pat = st.mean;
        double nAvg = ds->frames;
        if (qEnvironmentVariableIsSet("FD_REGION")) {
            const QStringList r = qEnvironmentVariable("FD_REGION").split(',');
            std::vector<int> pos;
            for (int y = r[1].toInt(); y < r[1].toInt() + r[3].toInt(); ++y)
                for (int x = r[0].toInt(); x < r[0].toInt() + r[2].toInt(); ++x) pos.push_back(y * ds->scanW + x);
            pat = FourD::meanPattern(*ds, pos, st.fixes);
            nAvg = pos.size();
        }
        FourD::PeakParams pr = pp;
        pr.countScale = nAvg;
        pr.maxPeaks = 150;
        auto pk = FourD::findPeaks(pat.data(), ds->dpW, ds->dpH, pr);
        const double det = L.g1x * L.g2y - L.g1y * L.g2x, gmin = std::min(std::hypot(L.g1x, L.g1y), std::hypot(L.g2x, L.g2y));
        std::vector<FourD::Peak> resid;
        for (const auto& q : pk) {
            const double dx = q.x - L.ox, dy = q.y - L.oy;
            const double h = std::round((L.g2y * dx - L.g2x * dy) / det), k = std::round((-L.g1y * dx + L.g1x * dy) / det);
            if (std::hypot(L.ox + h * L.g1x + k * L.g2x - q.x, L.oy + h * L.g1y + k * L.g2y - q.y) > 0.12 * gmin) resid.push_back(q);
        }
        std::vector<FourD::Peak> rp{{float(L.ox), float(L.oy), 1e6f}};
        rp.insert(rp.end(), resid.begin(), resid.end());
        std::printf("residual (non-matrix) spots: %zu of %zu\n", resid.size(), pk.size());
        for (int i = 0; i < std::min<int>(20, resid.size()); ++i) {
            const double r = std::hypot(resid[i].x - L.ox, resid[i].y - L.oy) * ds->dpCal;
            std::printf("   (%.1f, %.1f)  |g| %.4f 1/Å  d %.3f Å  I %.0f\n", resid[i].x, resid[i].y, r, 1 / r, resid[i].I);
        }
        QImage m = gray(pat, ds->dpW, ds->dpH, true).convertToFormat(QImage::Format_RGB32);
        QPainter p(&m);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor(255, 80, 80), 1.2));
        for (auto& q : resid) p.drawEllipse(QPointF(q.x + 0.5, q.y + 0.5), 6, 6);
        p.end();
        m.save(out + "/fd_resid.png");
        QList<QPair<double, QString>> res;
        for (int i = 1; i < args.size(); ++i) {
            auto c = Cryst::loadCif(args[i], &err);
            if (!c) continue;
            Acom::Phase ph;
            ph.name = c->formula;
            ph.crystal = *c;
            Acom::BankParams bp;
            bp.precessionDeg = ds->precessionDeg;
            bp.wavelength = ds->wavelengthA();
            bp.stepDeg = 1.0;
            Acom::Bank b = Acom::buildBank({ph}, bp);
            Acom::Match m1;
            Acom::calibrate(b, rp, L.ox, L.oy, ds->dpCal, 0.01, Acom::MatchParams(), &m1);
            res.append({m1.score, QString("%1 %2 (%3) %4").arg(m1.score, 0, 'f', 3).arg(c->formula, -16).arg(QFileInfo(args[i]).fileName(), -18)
                                     .arg(m1.tmpl >= 0 ? Acom::zoneString(*c, b.t[size_t(m1.tmpl)].dir) : "")});
        }
        std::sort(res.begin(), res.end(), [](auto& a, auto& b) { return a.first > b.first; });
        for (auto& r : res) std::printf("  %s\n", qPrintable(r.second));
        return 0;
    }
    // all patterns
    tm.restart();
    auto pl = FourD::findPeaksAll(*ds, st.fixes, pp, &job);
    std::printf("peaks in all patterns: %.1f s, %zu peaks (%.1f per pattern)\n", tm.elapsed() / 1000.0, pl.peaks.size(),
                double(pl.peaks.size()) / ds->frames);
    {
        std::vector<float> cnt(size_t(ds->frames));
        for (int i = 0; i < ds->frames; ++i) cnt[size_t(i)] = float(pl.count(i));
        gray(cnt, W, H, false, 0, 100).save(out + "/fd_npeaks.png");
    }
    if (L.valid()) {
        tm.restart();
        auto fits = FourD::fitLatticeAll(pl, L, 0.2, 5, &job);
        int nf = 0;
        for (auto& f : fits) nf += f.n > 0;
        const FourD::Lattice ref = FourD::medianLattice(fits, W, H, QRect());
        auto sm = FourD::strain(fits, ref, 0);
        std::printf("strain: %.2f s, fitted %d/%d; std exx %.3f%% eyy %.3f%% exy %.3f%% rot %.3f°\n", tm.elapsed() / 1000.0, nf, ds->frames,
                    100 * stdOf(sm.exx, sm.valid), 100 * stdOf(sm.eyy, sm.valid), 100 * stdOf(sm.exy, sm.valid), stdOf(sm.rot, sm.valid));
        diverging(sm.exx, sm.valid, W, H, 0.02).save(out + "/fd_exx.png");
        diverging(sm.eyy, sm.valid, W, H, 0.02).save(out + "/fd_eyy.png");
        diverging(sm.exy, sm.valid, W, H, 0.02).save(out + "/fd_exy.png");
        diverging(sm.rot, sm.valid, W, H, 2).save(out + "/fd_rot.png");
    }
    // phases
    if (args.size() > 1) {
        std::vector<Acom::Phase> phases;
        const QColor cols[] = {QColor(230, 80, 60), QColor(60, 160, 230), QColor(90, 200, 90), QColor(230, 190, 50), QColor(180, 90, 220)};
        for (int i = 1; i < args.size(); ++i) {
            auto c = Cryst::loadCif(args[i], &err);
            if (!c) {
                std::printf("CIF %s: %s\n", qPrintable(args[i]), qPrintable(err));
                continue;
            }
            Acom::Phase ph;
            ph.name = c->name.isEmpty() ? QFileInfo(args[i]).completeBaseName() : c->name;
            ph.crystal = *c;
            ph.color = cols[(i - 1) % 5];
            phases.push_back(ph);
        }
        Acom::BankParams bp;
        bp.precessionDeg = ds->precessionDeg;
        bp.wavelength = ds->wavelengthA();
        if (qEnvironmentVariableIsSet("FD_STEP")) bp.stepDeg = qEnvironmentVariable("FD_STEP").toDouble();
        // FD_ZONES="1=4,0,1;2=0,0,1/1,0,0": allowed zone axes per phase index (CIF order), FD_ZTOL = cone (deg)
        for (const QString& e : qEnvironmentVariable("FD_ZONES").split(';', Qt::SkipEmptyParts)) {
            const QStringList kv = e.split('=');
            const int pi = kv[0].toInt();
            if (kv.size() != 2 || pi < 0 || pi >= int(phases.size())) continue;
            for (const QString& z : kv[1].split('/')) {
                const QStringList u = z.split(',');
                if (u.size() == 3) phases[size_t(pi)].zones.push_back({u[0].toInt(), u[1].toInt(), u[2].toInt()});
            }
            if (qEnvironmentVariableIsSet("FD_ZTOL")) phases[size_t(pi)].zoneTolDeg = qEnvironmentVariable("FD_ZTOL").toDouble();
        }
        tm.restart();
        Acom::Bank bank = Acom::buildBank(phases, bp, &job);
        std::printf("bank: %.2f s, %zu templates", tm.elapsed() / 1000.0, bank.t.size());
        for (size_t i = 0; i < bank.phases.size(); ++i)
            std::printf("; %s: Laue %zu ops, %d dirs%s", qPrintable(bank.phases[i].name), bank.phases[i].laue.size(), bank.perPhase[i],
                        bank.phases[i].cubic ? " (cubic)" : "");
        std::printf("\n");
        Acom::MatchParams mpar;
        if (qEnvironmentVariableIsSet("FD_PHASETIME")) {  // cost per phase on the first 1024 patterns
            FourD::PeakList sub;
            const int n = std::min(1024, ds->frames);
            sub.start.assign(pl.start.begin(), pl.start.begin() + n + 1);
            sub.peaks.assign(pl.peaks.begin(), pl.peaks.begin() + sub.start[size_t(n)]);
            for (size_t i = 0; i < bank.phases.size(); ++i) {
                Acom::Bank one = Acom::buildBank({bank.phases[i]}, bp);
                size_t ns = 0;
                for (auto& t : one.t) ns += t.spots.size();
                std::atomic<long long> ev{0};
                Acom::g_evalCount = &ev;
                QElapsedTimer t1;
                t1.start();
                Acom::matchAll(one, sub, st.cx, st.cy, 15, ds->dpCal, Acom::MatchParams(), nullptr, ds->scanW);
                std::printf("   %-40s %5zu templates, %6.1f spots/template: %.2f s per 1024 patterns, %.0f evaluated per pattern\n", qPrintable(bank.phases[i].name), one.t.size(),
                            double(ns) / one.t.size(), t1.elapsed() / 1000.0, ev.load() / double(n));
                Acom::g_evalCount = nullptr;
            }
            return 0;
        }
        double bx, by;
        FourD::directBeam(mp.data(), int(mp.size()), st.cx, st.cy, 15, &bx, &by);
        Acom::Match mm;
        const double cal = Acom::calibrate(bank, mp, bx, by, ds->dpCal, qEnvironmentVariable("FD_CALRANGE", "0.1").toDouble(), mpar, &mm);
        std::printf("mean pattern: calibration %.6g 1/Å/px (%.2f%% from header); best %s %s, angle %.1f°, score %.3f, other phase %.3f\n", cal,
                    100 * (cal / ds->dpCal - 1), mm.phase >= 0 ? qPrintable(bank.phases[size_t(mm.phase)].name) : "-",
                    mm.tmpl >= 0 ? qPrintable(Acom::zoneString(bank.phases[size_t(mm.phase)].crystal, bank.t[size_t(mm.tmpl)].dir)) : "",
                    mm.angle, mm.score, mm.other);
        for (size_t i = 0; i < bank.phases.size(); ++i) {
            auto sp = Acom::toSpots(mp.data(), int(mp.size()), bx, by, cal, bank.p.gmax);
            auto m1 = Acom::matchSpots(bank, sp, mpar, int(i));
            std::printf("   only %s: %s score %.3f\n", qPrintable(bank.phases[i].name),
                        m1.tmpl >= 0 ? qPrintable(Acom::zoneString(bank.phases[i].crystal, bank.t[size_t(m1.tmpl)].dir)) : "-", m1.score);
        }
        {
            QImage m = gray(st.mean, ds->dpW, ds->dpH, true).convertToFormat(QImage::Format_RGB32);
            QPainter p(&m);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(QPen(QColor(255, 220, 0), 1.5));
            for (auto& s : Acom::simulate(bank, mm, bx, by, cal)) p.drawEllipse(QPointF(s.x, s.y), 2 + 6 * s.w, 2 + 6 * s.w);
            p.end();
            m.save(out + "/fd_mean_sim.png");
        }
        if (qEnvironmentVariableIsSet("FD_DIR")) {  // score one beam direction against the mean pattern over the calibration range
            const QStringList d = qEnvironmentVariable("FD_DIR").split(',');
            const Cryst::Crystal& c0 = bank.phases[0].crystal;
            const Cryst::V3 dir = c0.rvec(d[0].toInt(), d[1].toInt(), d[2].toInt());
            Acom::Bank one = bank;
            one.t = {Acom::makeTemplate(bank.phases[0], 0, dir, bank.p)};
            Acom::Match m1;
            const double c1 = Acom::calibrate(one, mp, bx, by, ds->dpCal, 0.3, mpar, &m1);
            {
                auto sp = Acom::toSpots(mp.data(), int(mp.size()), bx, by, c1, bank.p.gmax);
                double n2 = 0;
                for (auto& q : sp) n2 += q.w * q.w;
                std::printf("   measured %zu spots, |w| %.1f; strongest:", sp.size(), std::sqrt(n2));
                auto s2 = sp;
                std::sort(s2.begin(), s2.end(), [](auto& a, auto& b) { return a.w > b.w; });
                for (int k = 0; k < std::min<int>(14, s2.size()); ++k) std::printf(" (%.3f, %.0f°, %.0f)", s2[k].r, s2[k].a * 180 / M_PI, s2[k].w);
                std::printf("\n   template:");
                for (auto& q : one.t[0].spots) std::printf(" (%.3f, %.0f°, %.2f)", q.r, q.a * 180 / M_PI, q.w);
                std::printf("\n");
            }
            std::printf("   [%s] only: %zu spots, best cal %.6g (%.1f%%), score %.3f, angle %.1f\n", qPrintable(d.join(' ')), one.t[0].spots.size(), c1,
                        100 * (c1 / ds->dpCal - 1), m1.score, m1.angle);
        }
        tm.restart();
        mpar.prune = !qEnvironmentVariableIsSet("FD_NOPRUNE");
        mpar.fast = !qEnvironmentVariableIsSet("FD_FULL");
        if (qEnvironmentVariableIsSet("FD_MATRIX")) mpar.matrixPhase = qEnvironmentVariable("FD_MATRIX").toInt();      // index of the matrix CIF
        if (qEnvironmentVariableIsSet("FD_PMIN")) mpar.precipMin = qEnvironmentVariable("FD_PMIN").toDouble();
        auto matches = Acom::matchAll(bank, pl, st.cx, st.cy, 15, cal, mpar, &job, ds->scanW);
        if (qEnvironmentVariableIsSet("FD_CLEAN")) Acom::majorityFilter(matches, ds->scanW, ds->scanH);
        std::printf("phase/orientation: %.1f s\n", tm.elapsed() / 1000.0);
        std::vector<int> cnt(bank.phases.size() + 1, 0);
        QImage ph(W, H, QImage::Format_RGB32), ipf(W, H, QImage::Format_RGB32);
        std::vector<float> score(size_t(ds->frames)), rel(size_t(ds->frames));
        for (int i = 0; i < ds->frames; ++i) {
            const auto& m = matches[size_t(i)];
            score[size_t(i)] = m.score;
            rel[size_t(i)] = m.reliability();
            const int x = i % W, y = i / W;
            if (m.phase < 0) {
                ++cnt.back();
                ph.setPixel(x, y, 0), ipf.setPixel(x, y, 0);
                continue;
            }
            ++cnt[size_t(m.phase)];
            ph.setPixel(x, y, bank.phases[size_t(m.phase)].color.rgb());
            ipf.setPixel(x, y, Acom::ipfColor(bank.phases[size_t(m.phase)], bank.t[size_t(m.tmpl)].dir).rgb());
        }
        for (size_t i = 0; i < bank.phases.size(); ++i) std::printf("   %s: %.1f%%\n", qPrintable(bank.phases[i].name), 100.0 * cnt[i] / ds->frames);
        ph.save(out + "/fd_phase.png");
        {
            QFile f(out + "/fd_matches.txt");
            if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
                QTextStream ts(&f);
                // tmpl phase angle score other, then the beam direction (crystal Cartesian, unit) of the template
                for (const auto& m : matches) {
                    ts << m.tmpl << " " << m.phase << " " << m.angle << " " << m.score << " " << m.other;
                    if (m.tmpl >= 0) {
                        const auto& d = bank.t[size_t(m.tmpl)].dir;
                        const double n = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
                        ts << " " << d.x / n << " " << d.y / n << " " << d.z / n;
                    } else {
                        ts << " 0 0 0";
                    }
                    ts << "\n";
                }
            }
        }
        ipf.save(out + "/fd_ipf.png");
        gray(score, W, H, false).save(out + "/fd_score.png");
        gray(rel, W, H, false, 0, 100).save(out + "/fd_rel.png");
        // zone axis histogram
        QHash<QString, int> zones;
        for (const auto& m : matches)
            if (m.tmpl >= 0) zones[bank.phases[size_t(m.phase)].name + " " + Acom::zoneString(bank.phases[size_t(m.phase)].crystal, bank.t[size_t(m.tmpl)].dir)]++;
        QList<QPair<int, QString>> zl;
        for (auto it = zones.begin(); it != zones.end(); ++it) zl.append({it.value(), it.key()});
        std::sort(zl.begin(), zl.end(), [](auto& a, auto& b) { return a.first > b.first; });
        for (int i = 0; i < std::min<int>(8, zl.size()); ++i) std::printf("   zone %s: %d\n", qPrintable(zl[i].second), zl[i].first);
        Acom::ipfLegend(bank.phases[0], 160).save(out + "/fd_ipf_legend.png");
    }
    return 0;
}
