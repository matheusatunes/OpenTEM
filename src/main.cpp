#include "core/Processing.h"
#include "ui/MainWindow.h"
#include <QtEndian>
#include <hdf5.h>
#include <fftw3.h>
#include <complex>
#include <cstring>
#include "ui/TileTabs.h"
#include "ui/SignalTab.h"
#include "ui/Theme.h"
#include <QApplication>
#include <QFileOpenEvent>
#include <QGuiApplication>
#include <QIcon>
#include <numeric>
#include <cmath>
#include <random>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QFile>
#include <QSurfaceFormat>
#include <QImage>
#include <QButtonGroup>
#include "ui/SpectrumImageTab.h"
#include "ui/DisplayPanel.h"
#include "io/SiPresets.h"
#include "io/GatanDM.h"
#include "core/InSitu.h"
#include "core/Expr.h"
#include "ui/InSituTab.h"
#include "ui/FourDTab.h"
#include "ui/ParticleTab.h"
#include <QTextDocumentFragment>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QCheckBox>
#include <QComboBox>
#include <QPushButton>
#include <QDialog>
#include <QScrollArea>
#include <QDialogButtonBox>
#include <QMenu>
#include <QTabBar>
#include <QAction>
#include "core/Units.h"
#include "core/Eels.h"
#include "ui/EelsTab.h"
#include "ui/EftemDialog.h"
#include <QScrollBar>
#include "core/Xray.h"
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QTimer>
#include <QSlider>
#include "ui/ExportDialog.h"
#include <QLabel>
#include <QTableWidget>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QThread>
#include <QRegularExpression>
#include <QWindow>
#include <QLockFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSslSocket>
#include <QElapsedTimer>
#include <cstdio>
#include "io/VeloxEmd.h"
#include "ui/ProcessingPanel.h"
#include "core/SpectrumImage.h"
#include "core/Xray.h"
#include "core/Dpc.h"
#include "core/EdsQuant.h"
#include "ui/PeriodicTable.h"
#include "io/Figure.h"
#include "io/Export.h"
#include "core/Colormaps.h"
#include "core/Crystal.h"
#include <nlohmann/json.hpp>
#include <functional>
#include "core/Saed.h"
#include "core/Palettes.h"
#include <QPainter>
#include <QRadialGradient>
#include "io/CifLibrary.h"
#include "ui/SaedTab.h"
#include "ui/SpectrumView.h"
#include "ui/ImageView.h"

// --saedtest <file.emd|-> <a.cif> [b.cif …]: centre, rings and ring indexing on the first image.
static int saedTest(const QStringList& args) {
    Proc::init();
    ImagePtr img;
    if (args[0] != "-") {
        QString err;
        auto emd = VeloxEmd::open(args[0], &err);
        if (!emd) { std::printf("open failed: %s\n", qPrintable(err)); return 1; }
        for (int i = 0; i < int(emd->signalList().size()) && !img; ++i) img = emd->loadImage(i, 0);
        if (!img) { std::printf("no image\n"); return 1; }
    }
    std::vector<double> gRings;
    std::vector<Cryst::V2> realSpots;
    if (img) {
        const double pxA = Saed::pixelSizeInvA(*img) * (qEnvironmentVariableIsSet("SAED_CAL") ? qEnvironmentVariable("SAED_CAL").toDouble() : 1.0);
        std::printf("image %dx%d reciprocal=%d scale=%.6g (1/Å per px = %.6g)\n", img->width, img->height, img->reciprocal, img->scaleX, pxA);
        if (img->meta && qEnvironmentVariableIsSet("SAED_META")) {
            std::function<void(const nlohmann::json&, std::string)> walk = [&](const nlohmann::json& j, std::string path) {
                if (j.is_object()) { for (auto it = j.begin(); it != j.end(); ++it) walk(it.value(), path + "/" + it.key()); return; }
                QString p = QString::fromStdString(path);
                if (p.contains("inning", Qt::CaseInsensitive) || p.contains("PixelSize", Qt::CaseInsensitive) || p.contains("CameraLength") || p.contains("ReadoutArea") || p.contains("PhysicalPixel"))
                    std::printf("  meta %s = %s\n", path.c_str(), j.dump().c_str());
            };
            walk(*img->meta, "");
        }
        for (auto& p : img->properties) if (p.first.contains("Camera") || p.first.contains("High tension")) std::printf("  %s: %s\n", qPrintable(p.first), qPrintable(p.second));
        QElapsedTimer t; t.start();
        QPointF c = Saed::findCentre(*img);
        std::printf("centre (%.2f, %.2f) in %lld ms\n", c.x(), c.y(), t.elapsed());
        if (qEnvironmentVariableIsSet("SAED_PNG")) {  // quick look: binned log image with the centre marked
            const int f = std::max(1, img->width / 1024), W = img->width / f, H = img->height / f;
            std::vector<float> v(size_t(W) * H, 0.f);
            for (int y = 0; y < H * f; ++y) for (int x = 0; x < W * f; ++x) v[size_t(y / f) * W + x / f] += std::max(0.f, img->px[size_t(y) * img->width + x]);
            for (auto& q : v) q = std::log1p(q);
            auto mm = std::minmax_element(v.begin(), v.end());
            QImage q(W, H, QImage::Format_RGB32);
            for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) { int g = int(255 * (v[size_t(y) * W + x] - *mm.first) / (*mm.second - *mm.first + 1e-9)); q.setPixel(x, y, qRgb(g, g, g)); }
            for (int d = -12; d <= 12; ++d) { int cx = int(c.x() / f), cy = int(c.y() / f); if (cx + d >= 0 && cx + d < W) q.setPixel(cx + d, cy, qRgb(255, 0, 0)); if (cy + d >= 0 && cy + d < H) q.setPixel(cx, cy + d, qRgb(255, 0, 0)); }
            q.save(qEnvironmentVariable("SAED_PNG"));
        }
        t.restart();
        auto sp = Saed::findSpots(*img, c, 0.03 * img->width, qEnvironmentVariableIsSet("SAED_N") ? qEnvironmentVariable("SAED_N").toInt() : 30);
        std::printf("%zu spots in %lld ms\n", sp.size(), t.elapsed());
        int np = 0;
        c = Saed::refineCentreFriedel(sp, c, &np);
        std::printf("centre refined from %d Friedel pairs: (%.2f, %.2f)\n", np, c.x(), c.y());
        for (size_t i = 0; i < sp.size(); ++i) {
            Cryst::V2 g{(sp[i].x() - c.x()) * pxA, -(sp[i].y() - c.y()) * pxA};
            realSpots.push_back(g);
            if (i < (qEnvironmentVariableIsSet("SAED_SHOW") ? 999 : 12)) std::printf("  spot (%.1f, %.1f)  |g|=%.4f 1/Å  d=%.4f Å\n", sp[i].x(), sp[i].y(), std::hypot(g.x, g.y), 1 / std::hypot(g.x, g.y));
        }
        Saed::Distortion dist;
        if (qEnvironmentVariableIsSet("SAED_ELL")) {
            t.restart();
            const double gain = Saed::refineEllipse(*img, c, dist, 0.03 * img->width);
            std::printf("ellipse: axis ratio %.4f at %.1f°, centre (%.1f, %.1f), sharpness ×%.2f, %lld ms\n", dist.ratio(), dist.theta * 180 / M_PI, c.x(), c.y(), gain, t.elapsed());
        }
        auto prof = Saed::radialProfile(*img, c, 0.5, dist, qEnvironmentVariable("SAED_STAT", "0").toInt());
        std::vector<double> y; for (auto& p : prof) y.push_back(p.second);
        std::vector<double> resid;
        auto peaks = Saed::ringPeaks(y, 0.06 * img->width / 0.5, 40, qEnvironmentVariable("SAED_SIG", "3.5").toDouble(), &resid);
        if (qEnvironmentVariableIsSet("SAED_CSV")) {
            QFile f(qEnvironmentVariable("SAED_CSV"));
            if (f.open(QIODevice::WriteOnly)) for (size_t i = 0; i < resid.size(); ++i) f.write(QString("%1,%2\n").arg(prof[i].first).arg(resid[i]).toUtf8());
        }
        for (double i : peaks) {
            double r = prof[0].first + i * 0.5;
            double g = r * pxA;
            std::printf("  ring r=%.1f px  g=%.4f 1/Å  d=%.4f Å\n", r, g, g > 0 ? 1 / g : 0);
            gRings.push_back(g);
        }
    }
    for (int k = 1; k < args.size(); ++k) {
        QString err;
        auto c = Cryst::loadCif(args[k], &err);
        if (!c) { std::printf("%s: %s\n", qPrintable(args[k]), qPrintable(err)); continue; }
        std::printf("\n%s\n  %s  formula '%s'  ops %zu  asym %zu  cell %zu  V=%.2f\n", qPrintable(args[k]), qPrintable(c->summary()), qPrintable(c->formula), c->ops.size(), c->asym.size(), c->cell.size(), c->volume);
        for (auto& w : c->warnings) std::printf("  warning: %s\n", qPrintable(w));
        QElapsedTimer t; t.start();
        double gmax = 1.2;
        for (auto& g : realSpots) gmax = std::max(gmax, 1.05 * std::hypot(g.x, g.y));
        auto refl = Cryst::reflections(*c, gmax);
        auto fam = Cryst::families(refl);
        std::printf("  %zu reflections, %zu rings in %lld ms\n", refl.size(), fam.size(), t.elapsed());
        for (size_t i = 0; i < std::min<size_t>(fam.size(), 8); ++i)
            std::printf("    %-12s d=%.4f Å  I=%.3f  m=%d\n", qPrintable(QString(fam[i].label).remove(QChar(0x0305))), 1 / fam[i].g, fam[i].I, fam[i].mult);
        if (!gRings.empty()) {
            auto rs = Cryst::indexRings(fam, gRings, 2.0, 10.0);
            std::printf("  ring indexing: matched %d/%zu  rms %.2f %%  scale %.4f\n", rs.matched, gRings.size(), rs.rmsPct, rs.scale);
            for (auto& m : rs.matches)
                std::printf("    ring %d  d=%.4f  → %s  (%.3f %%)\n", m.ring, 1 / m.gMeas, m.family >= 0 ? qPrintable(QString(fam[size_t(m.family)].label).remove(QChar(0x0305))) : "—", m.errPct);
        }
        if (realSpots.size() >= 2) {
            t.restart();
            auto sols = Cryst::indexSpots(*c, refl, realSpots, 2.5, 2.0, qEnvironmentVariableIsSet("SAED_FREE") ? 1000.0 : 10.0, 5);
            if (qEnvironmentVariableIsSet("SAED_FREE") && !sols.empty()) {  // stage 2 with the found calibration
                const double k = 1 / sols[0].scale;
                std::printf("  stage 1 → calibration factor ×%.4f\n", k);
                std::vector<Cryst::V2> sp2;
                double gm = 1.2;
                for (auto& g : realSpots) { sp2.push_back({g.x * k, g.y * k}); gm = std::max(gm, 1.05 * k * std::hypot(g.x, g.y)); }
                auto refl2 = Cryst::reflections(*c, gm);
                sols = Cryst::indexSpots(*c, refl2, sp2, 2.5, 2.0, 5.0, 5);
            }
            std::printf("  REAL spots (%zu): %zu solutions in %lld ms\n", realSpots.size(), sols.size(), t.elapsed());
            for (auto& s : sols)
                std::printf("    zone %s  matched %d/%d  rms %.3f %%  scale %.4f  h1 %s h2 %s\n", qPrintable(Cryst::uvwString(s.uvw[0], s.uvw[1], s.uvw[2])), s.matched, s.total, s.rmsPct, s.scale,
                            qPrintable(Cryst::hklString(s.h1[0], s.h1[1], s.h1[2], true)), qPrintable(Cryst::hklString(s.h2[0], s.h2[1], s.h2[2], true)));
        }
        // synthetic spot test: [011] zone of this crystal, rotated 30°, scaled 3 %
        Cryst::SpotSolution truth;
        std::vector<Cryst::V2> spots;
        {
            std::vector<Cryst::Reflection> zone;
            int u = 0, v = 1, w = 1;
            for (auto& r : refl) if (r.h * u + r.k * v + r.l * w == 0 && r.g < 0.8) zone.push_back(r);
            Cryst::V3 n = c->rvec(u, v, w); n = n * (1 / Cryst::norm(n));
            Cryst::V3 e1 = zone.empty() ? Cryst::V3{1,0,0} : zone[0].gc * (1 / zone[0].g);
            Cryst::V3 e2 = Cryst::cross(n, e1);
            double th = 30 * M_PI / 180, sc = 1.03;
            for (size_t i = 0; i < std::min<size_t>(zone.size(), 6); ++i) {
                double x = Cryst::dot(zone[i].gc, e1), y = Cryst::dot(zone[i].gc, e2);
                spots.push_back({sc * (std::cos(th) * x - std::sin(th) * y), sc * (std::sin(th) * x + std::cos(th) * y)});
            }
        }
        if (spots.size() >= 3) {
            t.restart();
            auto sols = Cryst::indexSpots(*c, refl, spots, 2.5, 2.0, 10.0, 5);
            std::printf("  spot test ([011] zone, 6 spots, +3 %% scale): %zu solutions in %lld ms\n", sols.size(), t.elapsed());
            for (auto& s : sols)
                std::printf("    zone %s  matched %d/%d  rms %.3f %%  scale %.4f  h1 %s h2 %s\n", qPrintable(Cryst::uvwString(s.uvw[0], s.uvw[1], s.uvw[2])), s.matched, s.total, s.rmsPct, s.scale,
                            qPrintable(Cryst::hklString(s.h1[0], s.h1[1], s.h1[2], true)), qPrintable(Cryst::hklString(s.h2[0], s.h2[1], s.h2[2], true)));
        }
    }
    return 0;
}

// --selftest <file.emd>: run every processing operation on the first image.
static int selfTest(const QString& path) {
    Proc::init();
    QString err;
    auto emd = VeloxEmd::open(path, &err);
    if (!emd) { std::printf("open failed: %s\n", qPrintable(err)); return 1; }
    for (const auto& s : emd->signalList())
        std::printf("signal: %-20s kind=%d %dx%d frames=%d complex=%d ch=%d\n", qPrintable(s.title), int(s.kind), s.width, s.height, s.frames, s.complex, s.channels);
    ImagePtr img;
    for (int i = 0; i < int(emd->signalList().size()) && !img; ++i) img = emd->loadImage(i, 0);
    if (!img) { std::printf("no image\n"); return 1; }
    QRect roi(img->width / 4, img->height / 4, img->width / 2, img->height / 2);
    int fails = 0;
    for (const Ops::Def& d : Ops::all()) {
        QElapsedTimer t; t.start();
        ImagePtr r = d.run(*img, Ops::defaults(d), roi);
        bool ok = r && r->valid();
        double mn = 0, mx = 0;
        if (ok) { auto st = Proc::stats(*r); mn = st.min; mx = st.max; ok = std::isfinite(st.mean); }
        fails += !ok;
        std::printf("%-12s %-45s %6lld ms  %s  out %dx%d  range [%g, %g]\n", qPrintable(d.id), qPrintable(d.name), t.elapsed(), ok ? "OK  " : "FAIL",
                    r ? r->width : 0, r ? r->height : 0, mn, mx);
    }
    auto sp = emd->sumOfSpectra();
    if (sp) std::printf("spectrum sum: %zu channels, %.4f keV/ch, offset %.3f keV, total counts %.0f\n", sp->counts.size(), sp->dispersion, sp->offset,
                        std::accumulate(sp->counts.begin(), sp->counts.end(), 0.0));
    if (emd->hasSpectrumImage()) {
        QElapsedTimer t; t.start();
        auto eds = emd->loadEdsStreams(&err);
        if (!eds) { std::printf("EDX load failed: %s\n", qPrintable(err)); return 3; }
        std::printf("EDX streams: %dx%d, %d frames, %zu segments, %.0f MB, loaded in %lld ms, E0 %.0f kV, %.4f keV/ch offset %.3f\n",
                    eds->width, eds->height, eds->frames, eds->data.size(), eds->bytes() / 1048576.0, t.elapsed(), eds->e0, eds->dispersion, eds->offset);
        t.restart();
        auto spec = SI::spectrum(*eds, 0, eds->frames - 1);
        std::printf("decoded sum spectrum in %lld ms, total %.0f counts\n", t.elapsed(), std::accumulate(spec.begin(), spec.end(), 0.0));
        if (sp) {
            double maxdiff = 0;
            for (size_t i = 0; i < spec.size() && i < sp->counts.size(); ++i) maxdiff = std::max(maxdiff, std::fabs(spec[i] - sp->counts[i]));
            std::printf("max |decoded - Velox stored sum| per channel = %.0f\n", maxdiff);
        }
        auto zs = Xray::autoIdentify(spec, eds->dispersion, eds->offset);
        std::printf("auto ID:");
        for (int z : zs) std::printf(" %s", qPrintable(Xray::symbol(z)));
        std::printf("\nsaved maps in file: %s\n", qPrintable(emd->savedMapElements().join(", ")));
        // whole-map quant for the saved elements
        std::vector<int8_t> lut(size_t(eds->channels), -1);
        QStringList els = emd->savedMapElements();
        double tc = 0, ta = 0;
        std::vector<double> wt, at;
        for (const QString& e : els) {
            int z = Xray::zOf(e);
            auto ml = Xray::mainLine(z);
            double w = 1.2 * Xray::fwhm(ml.energy), gross = 0, l = 0, r = 0; int nc = 0, nl = 0, nr = 0;
            for (int c = 0; c < eds->channels; ++c) {
                double en = eds->offset + eds->dispersion * c;
                if (std::fabs(en - ml.energy) <= w / 2) { gross += spec[c]; ++nc; }
                if (en >= ml.energy - 1.5 * w && en <= ml.energy - w) { l += spec[c]; ++nl; }
                if (en >= ml.energy + w && en <= ml.energy + 1.5 * w) { r += spec[c]; ++nr; }
            }
            double bg = ((nl ? l / nl : 0) + (nr ? r / nr : 0)) / ((nl > 0) + (nr > 0)) * nc;
            double net = std::max(0.0, gross - std::min(bg, gross));
            double S = Xray::sensitivity(z, ml.name, eds->e0);
            double cw = S > 0 ? net / S : 0;
            wt.push_back(cw); at.push_back(cw / Xray::atomicWeight(z));
            tc += cw; ta += cw / Xray::atomicWeight(z);
            std::printf("  %-3s %-3s %.3f keV  net %10.0f  S %.3e\n", qPrintable(e), qPrintable(ml.name), ml.energy, net, S);
        }
        for (int i = 0; i < els.size(); ++i) std::printf("  %-3s wt%% %6.2f  at%% %6.2f\n", qPrintable(els[i]), 100 * wt[i] / tc, 100 * at[i] / ta);
        {
            std::vector<int> zs;
            for (const QString& e : els) zs.push_back(Xray::zOf(e));
            auto run = [&](const char* name, EdsQuant::Settings q) {
                QElapsedTimer tt; tt.start();
                auto o = EdsQuant::quantify(spec, eds->dispersion, eds->offset, zs, q);
                std::printf("  %-34s", name);
                for (auto& r : o.results) std::printf(" %s %.2f", qPrintable(Xray::symbol(r.z)), r.at);
                std::printf("  at%%  (%lld ms)\n", tt.elapsed());
            };
            EdsQuant::Settings q; q.e0 = eds->e0;
            q.bgModel = 1; run("side windows, Bethe-Powell rel.", q);
            q.bgModel = 0; run("multi-poly(2), Bethe-Powell rel.", q);
            q.fit = true; run("multi-poly + optimized fit", q);
            q.xsModel = 1; run("  … Bethe-Powell non-rel.", q);
            q.xsModel = 2; run("  … plain Bethe", q);
            q.xsModel = 0; q.absorption = true; q.thicknessNm = 100; run("  … + absorption 100 nm", q);
        }
        {   // chosen quantification lines and X-ray line overlaps (no data needed)
            auto ok = [&](const char* name, bool good, const QString& got) {
                fails += !good;
                std::printf("EDX %-45s %s  %s\n", name, good ? "OK  " : "FAIL", qPrintable(got));
            };
            const auto feL = EdsQuant::lineFor(26, "La"), feA = EdsQuant::lineFor(26, "");
            ok("line choice Fe La / automatic Fe Ka", feL.name == "La" && std::fabs(feL.energy - 0.7045) < 1e-4 && feA.name == "Ka",
               QString("%1 %2, %3 %4").arg(feL.name).arg(feL.energy).arg(feA.name).arg(feA.energy));
            std::vector<double> flat(2048, 100.0);
            EdsQuant::Settings q0; q0.e0 = 200;
            auto o = EdsQuant::quantify(flat, 0.01, 0.0, {26, 8}, q0, {"La", ""});
            ok("quantify uses the chosen line (Fe La)", o.results.size() == 2 && o.results[0].line == "La" && std::fabs(o.results[0].energy - 0.7045) < 1e-4,
               o.results.empty() ? QString("no result") : o.results[0].line);
            auto v = EdsQuant::overlaps({22, 23}, {"", ""}, 20);
            ok("overlap V Ka ↔ Ti Kb found (only that one)", v.size() == 1 && v[0].z == 23 && v[0].zOther == 22 && v[0].other.name == "Kb",
               v.empty() ? QString("none") : EdsQuant::describe(v[0]));
            // Pb is quantified with La (10.55 keV) automatically: S Ka and Mo La each overlap the other and Pb Ma (4);
            // with Pb on Ma, Pb overlaps both as well (6)
            auto spb = EdsQuant::overlaps({16, 42, 82}, {"", "", ""}, 20);
            auto spbM = EdsQuant::overlaps({16, 42, 82}, {"", "", "Ma"}, 20);
            ok("overlaps S Ka / Mo La / Pb (La 4, Ma 6)", spb.size() == 4 && spbM.size() == 6, QString("%1, %2").arg(spb.size()).arg(spbM.size()));
            auto fecr = EdsQuant::overlaps({24, 26}, {"", ""}, 20);
            ok("no overlap Cr Ka / Fe Ka", fecr.empty(), fecr.empty() ? QString("none") : EdsQuant::describe(fecr[0]));
        }
        t.restart();
        lut.assign(size_t(eds->channels), -1);
        for (int c = 0; c < eds->channels; ++c) lut[c] = int8_t(c % 8 == 0 ? (c / 8) % 8 : -1);
        auto m = SI::maps(*eds, lut, 8, 0, eds->frames - 1);
        std::printf("8 maps computed in %lld ms\n", t.elapsed());
    }
    {   // EELS core: reference values from exSpy 2.6 / Egerton, and a synthetic spectrum with known t/λ = 1
        auto chk = [&](const char* name, double got, double want, double tol) {
            const bool ok = std::isfinite(got) && std::fabs(got - want) <= tol;
            fails += !ok;
            std::printf("EELS %-44s %s  got %.5g, expected %.5g ± %.2g\n", name, ok ? "OK  " : "FAIL", got, want, tol);
        };
        chk("λ Iakoubovskii (4.23 g/cm³, 300 kV)", Eels::mfpIakoubovskii(4.23, 300), 154.1247, 1e-3);
        chk("angular correction (α 25, β 74.52 mrad)", Eels::iakoubovskiiAngularCorrection(4.23, 300, 25, 74.51906643354296), 1.0059338, 1e-6);
        chk("Z_eff TiO2 (Malis)", Eels::zeffMalis(Eels::parseComposition("TiO2")), 13.653, 2e-3);
        const auto c = Eels::parseComposition("Ti-6Al-4V");
        double al = 0;
        for (auto& [z, f] : c.atomic) if (z == 13) al = f;
        chk("Ti-6Al-4V (wt%) → Al at. fraction", al, 0.1019, 1e-3);
        chk("ρ mixture Fe-18Cr-8Ni (g/cm³)", Eels::densityMixture(Eels::parseComposition("Fe-18Cr-8Ni")), 7.86, 0.05);
        // synthetic low loss: ZLP (Gaussian, σ 0.6 eV, at +1.37 eV) ⊗ Poisson sum of a plasmon SSD with t/λ = 1
        const int n = 2048;
        const double e0 = -50, de = 0.2;
        std::vector<double> zl(n), ssd(n, 0.0), multi(n, 0.0), term(n, 0.0);
        for (int i = 0; i < n; ++i) {
            const double e = e0 + de * i;
            zl[size_t(i)] = std::exp(-0.5 * std::pow((e - 1.37) / 0.6, 2));
            const double ep = e;  // plasmon (Drude-like) at 22 eV, 6 eV wide, starting above 4 eV (loss relative to the ZLP)
            ssd[size_t(i)] = ep > 4 ? ep * 6 * 22 * 22 / (std::pow(ep * ep - 22 * 22, 2) + std::pow(ep * 6, 2)) : 0;
        }
        double zs = 0, ss = 0;
        for (int i = 0; i < n; ++i) { zs += zl[size_t(i)]; ss += ssd[size_t(i)]; }
        for (double& v : zl) v *= 1e5 / zs;
        for (double& v : ssd) v /= ss;  // unit area (per channel)
        // multiple scattering by direct convolution (ZLP centred kernel): J = Σ_k (t/λ)^k/k! e^{-t/λ} Z ⊗ S^{⊗k}
        const int z0 = int(std::lround((0 - e0) / de));  // channel of 0 eV
        std::vector<double> sk(n, 0.0);
        sk[size_t(z0)] = 1;  // δ at 0 eV
        double fact = 1;
        for (int k = 0; k <= 8; ++k) {
            if (k > 0) {
                std::vector<double> nx(n, 0.0);
                for (int i = 0; i < n; ++i) if (sk[size_t(i)] != 0) for (int j = 0; j + i - z0 < n; ++j) if (j + i - z0 >= 0) nx[size_t(j + i - z0)] += sk[size_t(i)] * ssd[size_t(j)];
                sk = nx;
                fact *= k;
            }
            for (int i = 0; i < n; ++i) term[size_t(i)] += sk[size_t(i)] / fact * std::exp(-1.0);
        }
        for (int i = 0; i < n; ++i) for (int j = 0; j < n; ++j) { const int o = i + j - z0; if (o >= 0 && o < n && term[size_t(j)] != 0) multi[size_t(o)] += zl[size_t(i)] * term[size_t(j)]; }
        chk("ZLP position (synthetic, eV)", Eels::zlpPosition(multi.data(), n, e0, de), 1.37, 0.05);
        chk("t/λ log-ratio (synthetic, true 1)", Eels::logRatioSpectrum(multi, e0, de), 1.0, 0.03);
        double I0 = 0;
        const auto rec = Eels::fourierLog(multi, e0, de, false, &I0);
        double rs = 0;
        for (double v : rec) rs += v;
        chk("Fourier-log SSD area / I0 (true t/λ = 1)", rs / I0, 1.0, 0.05);
        double rp = 0, ep = 0;
        for (int i = 0; i < n; ++i) if (rec[size_t(i)] > rp) { rp = rec[size_t(i)]; ep = e0 + de * i; }
        // expected: true SSD ⊗ ZLP shape (unit area), i.e. at the ZLP position like exSpy's result
        std::vector<double> want(n, 0.0);
        for (int i = 0; i < n; ++i) for (int j = 0; j < n; ++j) { const int o = i + j - z0; if (o >= 0 && o < n) want[size_t(o)] += zl[size_t(i)] / 1e5 * ssd[size_t(j)]; }
        double tp = 0, et = 0;
        for (int i = 0; i < n; ++i) if (want[size_t(i)] > tp) { tp = want[size_t(i)]; et = e0 + de * i; }
        chk("Fourier-log SSD peak = true SSD⊗ZLP peak (eV)", ep, et, 0.4);
        double sd = 0, sr = 0;  // shape, 6–150 eV
        for (int i = 0; i < n; ++i) if (e0 + de * i > 6 && e0 + de * i < 150) { sd += std::fabs(rec[size_t(i)] / I0 - want[size_t(i)]); sr += want[size_t(i)]; }
        chk("Fourier-log SSD shape (L1 error / area)", sd / sr, 0.0, 0.05);
        {   // automatic edge search: power law + C K step, Ti L3/L2 white lines, O K step, Poisson noise
            std::mt19937 rng(12345);
            std::vector<double> sp(3456);
            const double ce0 = 220, cde = 0.9;
            for (size_t i = 0; i < sp.size(); ++i) {
                const double e = ce0 + cde * double(i);
                double f = 1;
                if (e > 284) f += 0.06 * std::pow(e / 284, -1.5);
                if (e > 456) f += 0.5 * std::pow(e / 456, -1.5) + 1.2 / (1 + std::pow((e - 458.5) / 1.2, 2)) + 1.0 / (1 + std::pow((e - 464) / 1.5, 2));
                if (e > 532) f += 0.1 * std::pow(e / 532, -1.5);
                const double mean = 4e5 * std::pow(e / 300, -3.0) * f;
                sp[i] = std::poisson_distribution<long>(mean)(rng);
            }
            QStringList found;
            int confident = 0;
            for (auto& c : Eels::findEdges(sp, ce0, cde, 6))
                if (c.best >= 0.3 && c.significance >= 8 && !c.matches.empty()) { found << c.matches.front().first.label(); ++confident; }
            const bool ok = found == QStringList{"C K", "Ti L2,3", "O K"};
            fails += !ok;
            std::printf("EELS %-44s %s  found: %s\n", "auto edge search (synthetic C K, Ti L, O K)", ok ? "OK  " : "FAIL", qPrintable(found.join(", ")));
            int falseAlarms = 0;  // the same background without edges, 20 noise realisations
            for (int rep = 0; rep < 20; ++rep) {
                for (size_t i = 0; i < sp.size(); ++i) sp[i] = std::poisson_distribution<long>(4e5 * std::pow((ce0 + cde * double(i)) / 300, -3.0))(rng);
                for (auto& c : Eels::findEdges(sp, ce0, cde, 6)) falseAlarms += c.best >= 0.3 && c.significance >= 8;
            }
            fails += falseAlarms > 0;
            std::printf("EELS %-44s %s  %d confident false edges in 20 edge-free spectra\n", "auto edge search, no edges", falseAlarms ? "FAIL" : "OK  ", falseAlarms);
        }
    }
    return fails ? 2 : 0;
}

// --exporttest <file.emd> <outdir>: DPC analysis + every export format.
static int exportTest(const QString& path, const QString& out) {
    Proc::init();
    QString err;
    auto emd = VeloxEmd::open(path, &err);
    if (!emd) return 1;
    ImagePtr c;
    for (int i = 0; i < int(emd->signalList().size()) && !c; ++i)
        if (emd->signalList()[size_t(i)].complex) c = emd->loadImage(i, 0);
    if (!c) { std::printf("no complex DPC signal\n"); return 1; }
    QElapsedTimer t; t.start();
    auto f = Dpc::compute(*c, 2.0, false);
    double ref = 1;
    auto arrows = Dpc::arrowField(*f.mag, *f.angle, 64, false, false, &ref);
    std::vector<double> frac;
    QImage seg = Dpc::segmentation(*f.mag, *f.angle, {{-30, 30, Qt::red}, {120, 180, Qt::blue}}, 1.0, false, false, &frac);
    std::printf("DPC %dx%d: fields+arrows+segmentation in %lld ms, %zu arrows, segments %.1f %% / %.1f %%\n", c->width, c->height, t.elapsed(),
                arrows.size(), frac[0] * 100, frac[1] * 100);
    DisplayParams dm; dm.colormap = Colormaps::indexOf("Inferno");
    auto lv = Proc::autoLevels(*f.mag); dm.vmin = lv.first; dm.vmax = lv.second;
    Figure::Panel pm; pm.image = Render::toQImage(*f.mag, dm); pm.scaleX = c->scaleX; pm.title = "magnitude";
    pm.cb = {Figure::ColorBar::Lut, dm.colormap, dm.vmin, dm.vmax, "|DPC|"};
    Dpc::ArrowParams ap; ap.step = 64;
    pm.overlay = [arrows, ref, ap](QPainter& p, const QTransform& T) { Dpc::drawArrows(p, arrows, ref, ap, T); };
    Figure::Panel pc; pc.image = Dpc::directionRgb(*f.mag, *f.angle, true, false); pc.scaleX = c->scaleX; pc.title = "magnitude + angle";
    pc.cb.kind = Figure::ColorBar::Wheel; pc.cb.label = "hue = direction";
    Figure::Panel ps; ps.image = seg; ps.scaleX = c->scaleX; ps.title = "segmentation"; ps.cb.kind = Figure::ColorBar::Cyclic;
    ps.chips = {{"-30…30°", Qt::red}, {"120…180°", Qt::blue}};
    Figure::Options o; o.dataBar = true;
    for (auto& p : QList<Figure::Panel*>{&pm, &pc, &ps}) p->dataBar = c->title + "  ·  200 kV";
    QDir().mkpath(out);
    for (const QString& fmt : QStringList{"png", "jpg", "tif", "pdf", "svg"}) {
        t.restart();
        bool ok = Figure::save(out + "/dpc_figure." + fmt, fmt, {pm, pc, ps}, o, &err);
        std::printf("figure %-4s %s %lld ms %s\n", qPrintable(fmt), ok ? "OK  " : "FAIL", t.elapsed(), ok ? "" : qPrintable(err));
    }
    bool ok16 = Figure::writeTiff16(out + "/mag16.tif", *f.mag, true, &err), okc = Figure::writeCsv(out + "/mag.csv", *f.mag, &err),
         okn = Figure::writeNpy(out + "/mag.npy", *f.mag, &err), okj = Figure::writeMetadataJson(out + "/mag.json", *f.mag, &err);
    std::printf("raw: tiff16 %d csv %d npy %d json %d\n", ok16, okc, okn, okj);
    return 0;
}

// macOS delivers files opened from Finder (double-click, "Open With", drag on the Dock icon) as
// QFileOpenEvent instead of command-line arguments.
class FileOpenFilter : public QObject {
public:
    explicit FileOpenFilter(MainWindow* w) : m_w(w) {}
    bool eventFilter(QObject* o, QEvent* e) override {
        if (e->type() == QEvent::FileOpen) {
            const QString f = static_cast<QFileOpenEvent*>(e)->file();
            if (!f.isEmpty()) m_w->openPath(f);
            return true;
        }
        return QObject::eventFilter(o, e);
    }
private:
    MainWindow* m_w;
};

int fourDTest(const QStringList& args);

// ---- single window: a second launch (double-click on another file) hands its files to the running OpenTEM
namespace SingleInstance {
QString name() {
    QString u = qEnvironmentVariable("USER", qEnvironmentVariable("USERNAME", "user"));
    return "OpenTEM-" + u.remove(QRegularExpression("[^A-Za-z0-9_.-]"));
}
// true = a running OpenTEM took the files (this process should exit)
bool sendToRunning(const QStringList& files) {
    QLocalSocket s;
    s.connectToServer(name());
    if (!s.waitForConnected(400)) return false;
    QByteArray msg = "OPENTEM 1\n";
    for (const QString& f : files) msg += f.toUtf8() + "\n";
    s.write(msg);
    s.flush();
    const bool ok = s.waitForBytesWritten(2000) || s.bytesToWrite() == 0;
    s.disconnectFromServer();
    if (s.state() != QLocalSocket::UnconnectedState) s.waitForDisconnected(1000);
    return ok;
}
// Listen for later launches. Call only while holding the election lock (see main): nobody answered,
// so a leftover socket file is stale (crash / kill) and can be replaced.
QLocalServer* listen(QObject* parent) {
    auto* srv = new QLocalServer(parent);
    srv->setSocketOptions(QLocalServer::UserAccessOption);
    if (!srv->listen(name())) {
        QLocalServer::removeServer(name());
        if (!srv->listen(name()))
            std::fprintf(stderr, "OpenTEM: single-window server not available (%s); files from other launches open new windows\n", qPrintable(srv->errorString()));
    }
    return srv;
}
void accept(QLocalServer* srv, MainWindow* w) {
    QObject::connect(srv, &QLocalServer::newConnection, w, [srv, w] {
        while (QLocalSocket* c = srv->nextPendingConnection()) {
            auto buf = std::make_shared<QByteArray>();
            QObject::connect(c, &QLocalSocket::readyRead, c, [c, buf] { *buf += c->readAll(); });
            QObject::connect(c, &QLocalSocket::disconnected, w, [c, buf, w] {
                *buf += c->readAll();
                c->deleteLater();
                const QList<QByteArray> lines = buf->split('\n');
                if (lines.isEmpty() || !lines.first().startsWith("OPENTEM")) return;
                if (QGuiApplication::platformName() != "offscreen") {  // offscreen = tests: no window
                    if (w->isMinimized()) w->showNormal();
                    w->show();
                    w->raise();
                    w->activateWindow();
                    if (w->windowHandle()) w->windowHandle()->requestActivate();
                }
                for (int i = 1; i < lines.size(); ++i) {
                    const QString f = QString::fromUtf8(lines[i]).trimmed();
                    if (f.isEmpty() || !QFileInfo::exists(f)) continue;
                    std::fprintf(stderr, "OpenTEM: opening %s (from another launch)\n", qPrintable(f));
                    w->openPath(f);
                }
            });
        }
    });
}
}  // namespace SingleInstance

int main(int argc, char** argv) {
    QSurfaceFormat fmt;
    fmt.setVersion(3, 3);
    fmt.setProfile(QSurfaceFormat::CoreProfile);
    // 4× MSAA: QPainter only antialiases paths (overlay labels, scale bar, arrows) on GL widgets
    // when the framebuffer is multisampled; the image itself is drawn as a textured quad.
    fmt.setSamples(4);
    fmt.setSwapInterval(1);
    QSurfaceFormat::setDefaultFormat(fmt);

    if (argc == 4 && QString(argv[1]) == "--exporttest") {
        QGuiApplication g(argc, argv);
        return exportTest(QString::fromLocal8Bit(argv[2]), QString::fromLocal8Bit(argv[3]));
    }
    if (argc == 4 && QString(argv[1]) == "--rottest") {  // rotate the first image 30° in all corner modes
        QGuiApplication g(argc, argv);
        QString err;
        auto emd = VeloxEmd::open(QString::fromLocal8Bit(argv[2]), &err);
        if (!emd) return 1;
        ImagePtr img;
        for (int i = 0; i < int(emd->signalList().size()) && !img; ++i) img = emd->loadImage(i, 0);
        for (int mode = 0; mode < 3; ++mode) {
            auto r = Proc::rotateFree(*img, 30, mode);
            std::printf("mode %d: %dx%d → %dx%d  pixel %.4g → %.4g  aspect %.4f → %.4f\n", mode, img->width, img->height, r->width, r->height, img->scaleX, r->scaleX,
                        double(img->width) / img->height, double(r->width) / r->height);
            DisplayParams d;
            auto lv = Proc::autoLevels(*r, 0.5, 99.5);
            d.vmin = lv.first;
            d.vmax = lv.second;
            QImage q = Render::toQImage(*r, d).scaled(400, 400, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            q.save(QString::fromLocal8Bit(argv[3]) + QString("_%1.png").arg(mode));
        }
        return 0;
    }
    if (argc >= 3 && QString(argv[1]) == "--multitest") {  // synthetic multiphase ring pattern vs the built-in black-mass pack
        QCoreApplication core(argc, argv);
        std::vector<Cryst::Crystal> cr;
        std::vector<QString> names;
        QFile pf(":/packs/battery_black_mass/pack.json");
        pf.open(QIODevice::ReadOnly);
        const QJsonArray ph = QJsonDocument::fromJson(pf.readAll()).object()["phases"].toArray();
        for (const auto& v : ph) {
            QFile f(":/packs/battery_black_mass/" + v.toObject()["cod"].toString() + ".cif");
            f.open(QIODevice::ReadOnly);
            QString e;
            auto c = Cryst::parseCif(QString::fromUtf8(f.readAll()), &e);
            if (!c) continue;
            c->name = v.toObject()["label"].toString();
            cr.push_back(*c);
            names.push_back(c->name);
        }
        std::vector<std::vector<Cryst::Family>> fam;
        for (auto& c : cr) fam.push_back(Cryst::families(Cryst::reflections(c, 1.0)));
        // mixture: phases whose labels start with argv[2..]; strongest rings (I>0.15) in 0.25..0.95 1/Å, noise, scale 1.03
        std::vector<double> g;
        std::srand(7);
        for (int i = 2; i < argc; ++i)
            for (size_t k = 0; k < cr.size(); ++k)
                if (names[k] == QString::fromLocal8Bit(argv[i]) || names[k].section(' ', 0, 0) == QString::fromLocal8Bit(argv[i])) {
                    int n = 0;
                    for (auto& f : fam[k]) if (f.g > 0.25 && f.g < 0.95 && f.I > 0.15 && n < 6) { g.push_back(f.g * qEnvironmentVariable("MT_SCALE", "1.03").toDouble() * (1 + 0.003 * ((std::rand() % 200) / 100.0 - 1))); ++n; }
                    std::printf("truth: %s (%d rings)\n", qPrintable(names[k]), n);
                }
        std::sort(g.begin(), g.end());
        std::vector<double> gm;
        for (double v : g) if (gm.empty() || v / gm.back() - 1 > 0.006) gm.push_back(v);  // overlapping rings are one ring
        std::printf("%zu measured rings\n", gm.size());
        std::vector<const std::vector<Cryst::Family>*> fp;
        for (auto& f : fam) fp.push_back(&f);
        auto r = Cryst::indexRingsMulti(fp, gm, qEnvironmentVariable("MT_TOL", "1.5").toDouble(), qEnvironmentVariable("MT_CALTOL", "5").toDouble());
        std::printf("common scale %.4f\n", r.scale);
        for (auto& a : r.phases) {
            QStringList alt;
            for (int p : a.alternatives) alt << names[size_t(p)];
            std::printf("  %-34s new %zu  matched %d  coverage %.2f  rms %.2f %%  %s\n", qPrintable(names[size_t(a.phase)]), a.newRings.size(), a.sol.matched, a.coverage, a.sol.rmsPct,
                        alt.isEmpty() ? "" : qPrintable("≈ " + alt.join(", ")));
        }
        std::printf("  unexplained: %zu\n", r.unexplained.size());
        // lattice-only screening ranking
        std::vector<std::pair<double, QString>> sc;
        for (size_t k = 0; k < cr.size(); ++k) {
            auto lg = Cryst::latticeRingG(cr[k].a, cr[k].b, cr[k].c, cr[k].alpha, cr[k].beta, cr[k].gamma, cr[k].spaceGroup, 1.0);
            auto s = Cryst::screenRings(lg, gm, 1.5, 5.0);
            sc.push_back({s.score, names[k] + QString("  (%1 rings)").arg(s.matched)});
        }
        std::sort(sc.rbegin(), sc.rend());
        std::printf("lattice screening top 8:\n");
        for (size_t i = 0; i < 8 && i < sc.size(); ++i) std::printf("  %.2f  %s\n", sc[i].first, qPrintable(sc[i].second));
        return 0;
    }
    if (argc >= 4 && QString(argv[1]) == "--fourdui") {  // 4D-STEM workspace off-screen (never shown): all steps, maps saved to outdir
        QApplication app(argc, argv);
        QCoreApplication::setOrganizationName("OpenTEM-test");  // keep the user's settings (saved calibrations) untouched
        QString err;
        auto ds = FourD::Dataset::open(QString::fromLocal8Bit(argv[2]), &err);
        if (!ds) {
            std::printf("open failed: %s\n", qPrintable(err));
            return 1;
        }
        if (qEnvironmentVariableIsSet("FD_CAL")) ds->dpCal = qEnvironmentVariable("FD_CAL").toDouble();   // files without metadata (.mib)
        if (qEnvironmentVariableIsSet("FD_KV")) ds->energyKeV = qEnvironmentVariable("FD_KV").toDouble();
        if (qEnvironmentVariableIsSet("FD_PREC")) ds->precessionDeg = qEnvironmentVariable("FD_PREC").toDouble();
        QElapsedTimer t;
        t.start();
        FourDTab tab(std::shared_ptr<FourD::Dataset>(ds.release()));
        tab.resize(1600, 900);
        QStringList cifs;
        for (int i = 4; i < argc; ++i) cifs << QString::fromLocal8Bit(argv[i]);
        tab.testRunAll(cifs);
        const QString out = QString::fromLocal8Bit(argv[3]);
        QDir().mkpath(out);
        std::printf("maps: %s (%.1f s)\n", qPrintable(tab.mapNames().join(" | ")), t.elapsed() / 1000.0);
        if (!tab.saveAllMapsTo(out, "test", &err)) std::printf("save failed: %s\n", qPrintable(err));
        if (qEnvironmentVariableIsSet("FD_REGION")) {
            const QStringList r = qEnvironmentVariable("FD_REGION").split(',');
            tab.testRegion(QRect(r[0].toInt(), r[1].toInt(), r[2].toInt(), r[3].toInt()));
            tab.saveAllMapsTo(out + "/region", "region", &err);
        }
        tab.selectPosition(40, 60);
        if (qEnvironmentVariableIsSet("FD_PANELS")) tab.testPanels(qEnvironmentVariable("FD_PANELS").toInt(), out + "/panels.png");
        for (const QString& m : {QString("Virtual bright field"), QString("εxx"), QString("Phase"), QString("Orientation (beam direction, IPF)")}) {
            tab.showMap(m);
            tab.testSaveViews(out + "/view_" + QString(m).replace(QRegularExpression("[^A-Za-z]+"), "_"));
        }
        if (auto* sc = tab.findChild<QScrollArea*>()) {  // the control panel (plain widgets: safe to render off-screen)
            tab.resize(1920, 1250);
            sc->resize(sc->width(), 1250);
            sc->widget()->resize(sc->viewport()->width(), sc->widget()->sizeHint().height());
            sc->widget()->grab().save(out + "/panel.png");
            std::printf("panel: viewport %d px, content min %d px\n", sc->viewport()->width(), sc->widget()->minimumSizeHint().width());
        }
        for (const auto& [k, v] : tab.properties()) std::printf("  %s: %s\n", qPrintable(k), qPrintable(v));
        return 0;
    }
    if (argc >= 3 && QString(argv[1]) == "--fourdtest") {  // 4D-STEM core: stats, virtual images, peaks, strain, phase/orientation
        QGuiApplication g(argc, argv);
        QStringList a;
        for (int i = 2; i < argc; ++i) a << QString::fromLocal8Bit(argv[i]);
        return fourDTest(a);
    }
    if (argc >= 2 && QString(argv[1]) == "--libtest") {  // local CIF library: list + searches
        QCoreApplication core(argc, argv);
        QCoreApplication::setApplicationName("OpenTEM");
        QCoreApplication::setOrganizationName("OpenTEM");
        auto& lib = CifLibrary::instance();
        std::printf("library: %s\n", qPrintable(lib.dir()));
        for (const auto& p : lib.packs()) {
            std::printf("pack '%s' (%s): %lld phases, %d installed\n", qPrintable(p.name), p.builtin ? "built-in" : "user", (long long)p.phases.size(), p.installed);
            if (qEnvironmentVariableIsSet("LIB_INSTALL")) {
                QStringList miss;
                auto keys = lib.installPack(p, &miss);
                std::printf("  installed %lld, missing %lld\n", (long long)keys.size(), (long long)miss.size());
            }
        }
        for (auto& e : lib.entries())
            std::printf("  %-22s %-12s %-10s %-26s %s\n", qPrintable(e.key), qPrintable(e.formula), qPrintable(e.spaceGroup), qPrintable(e.cell()), qPrintable(e.name));
        for (int i = 2; i < argc; ++i) {
            auto hits = lib.search(QString::fromLocal8Bit(argv[i]));
            QStringList k;
            for (auto& e : hits) k << e.key;
            std::printf("search '%s' → %lld: %s\n", argv[i], (long long)hits.size(), qPrintable(k.join(", ")));
        }
        return 0;
    }
    if (argc == 3 && QString(argv[1]) == "--codtest") {  // COD search through Qt Network, as the SAED tab does it
        QCoreApplication core(argc, argv);
        std::printf("TLS backends: %s  active: %s  supportsSsl=%d\n", qPrintable(QSslSocket::availableBackends().join(",")),
                    qPrintable(QSslSocket::activeBackend()), QSslSocket::supportsSsl());
        QNetworkAccessManager nam;
        QUrl url(QString("https://www.crystallography.net/cod/result?format=json&") + argv[2]);
        QNetworkRequest req(url);
        req.setHeader(QNetworkRequest::UserAgentHeader, "OpenTEM/" BV_VERSION);
        req.setTransferTimeout(120000);
        QNetworkReply* r = nam.get(req);
        QObject::connect(r, &QNetworkReply::finished, &core, [&] {
            QByteArray b = r->readAll();
            std::printf("url %s\nerror %d %s\nHTTP %d, %lld bytes: %.200s\n", qPrintable(url.toString()), int(r->error()), qPrintable(r->errorString()),
                        r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), (long long)b.size(), b.constData());
            core.quit();
        });
        return core.exec();
    }
    if (argc == 4 && QString(argv[1]) == "--shot") {  // screenshot of the real main window off-screen (views drawn in software)
        // env: BV_MODULE="menu text prefix|…" (triggered in order), BV_TAB=<class name or tab-title prefix> to bring to front,
        // BV_SIZE=WxH (default 1600x1000), BV_WAIT=ms before the shot (default 9000), BV_THEME=<theme key>,
        // BV_FOLDER=<folder listed in Experiments>, BV_EXPVIEW=0|1|2 (icons / list / tree).
        // Use XDG_CONFIG_HOME=<scratch dir> so the user's settings are never touched.
        QApplication app(argc, argv);
        QApplication::setApplicationName("OpenTEM");
        QApplication::setOrganizationName("OpenTEM");
        Theme::apply(app);
        Proc::init();
        if (qEnvironmentVariableIsSet("BV_PT_JSON")) {  // particle settings for the shot (scratch config only)
            QFile f(qEnvironmentVariable("BV_PT_JSON"));
            if (f.open(QIODevice::ReadOnly)) QSettings().setValue("particles/params", QJsonDocument::fromJson(f.readAll()).toJson(QJsonDocument::Compact));
        }
        if (qEnvironmentVariableIsSet("BV_EXPVIEW")) QSettings().setValue("experiments/view", qEnvironmentVariableIntValue("BV_EXPVIEW"));  // 0 icons, 1 list, 2 tree
        MainWindow w;
        const QStringList sz = qEnvironmentVariable("BV_SIZE", "1600x1000").split('x');
        w.resize(sz[0].toInt(), sz[1].toInt());
        if (qEnvironmentVariableIsSet("BV_FOLDER")) w.openPath(qEnvironmentVariable("BV_FOLDER"));  // list a folder in Experiments first
        if (QString(argv[2]) != "-") w.openPath(QString::fromLocal8Bit(argv[2]));
        const QStringList acts = qEnvironmentVariable("BV_MODULE").split('|', Qt::SkipEmptyParts);
        for (int k = 0; k < acts.size(); ++k)
            QTimer::singleShot(2500 + 600 * k, [&w, pre = acts[k]] {
                for (QAction* a : w.findChildren<QAction*>())
                    if (a->text().startsWith(pre)) { std::printf("trigger: %s\n", qPrintable(a->text())); a->trigger(); return; }
                std::printf("no action: %s\n", qPrintable(pre));
            });
        const int wait = qEnvironmentVariable("BV_WAIT", "9000").toInt();
        QTimer::singleShot(wait - 1500, [&w] {  // BV_LINES="Zr=Ka;Fe=La": choose X-ray lines in the periodic table
            auto* pt = w.findChild<PeriodicTable*>();
            if (!pt) return;
            for (const QString& kv : qEnvironmentVariable("BV_LINES").split(';', Qt::SkipEmptyParts)) {
                const QStringList a = kv.split('=');
                if (a.size() == 2) pt->chooseLine(Xray::zOf(a[0]), a[1]);
            }
        });
        QTimer::singleShot(wait - 400, [&w] {
            const QString want = qEnvironmentVariable("BV_TAB");
            if (want.isEmpty()) return;
            for (auto* t : w.findChildren<TileTabs*>())
                for (int i = 0; i < t->count(); ++i)
                    if (QString(t->widget(i)->metaObject()->className()) == want || t->tabBar()->tabText(i).startsWith(want)) { t->setCurrentIndex(i); return; }
        });
        QTimer::singleShot(wait, [&] {
            if (qEnvironmentVariableIsSet("BV_ZOOM")) {  // screen px per image px for every visible view (after a first layout pass)
                w.grab();
                for (ImageView* v : w.findChildren<ImageView*>())
                    if (v->isVisibleTo(&w) && v->image()) v->zoomTo(qEnvironmentVariable("BV_ZOOM").toDouble());
            }
            QImage im = w.grab().toImage().convertToFormat(QImage::Format_RGB32);
            QPainter p(&im);
            for (ImageView* v : w.findChildren<ImageView*>())
                if (v->isVisibleTo(&w) && v->width() > 4 && v->height() > 4) p.drawImage(v->mapTo(&w, QPoint(0, 0)), v->renderSoftware());
            // BV_PT_MENU=<symbol>: paint the periodic table's line menu of that element next to its button
            if (auto* pt = w.findChild<PeriodicTable*>(); pt && qEnvironmentVariableIsSet("BV_PT_MENU")) {
                const int z = Xray::zOf(qEnvironmentVariable("BV_PT_MENU"));
                if (QWidget* b = pt->button(z); b && b->isVisibleTo(&w)) {
                    QMenu* m = pt->buildLineMenu(z);
                    m->adjustSize();
                    QPoint at = b->mapTo(&w, QPoint(b->width() / 2, b->height() / 2));
                    at.setX(std::min(at.x(), im.width() - m->width() - 4));
                    at.setY(std::min(at.y(), im.height() - m->height() - 4));
                    p.drawImage(at, m->grab().toImage());
                    delete m;
                }
            }
            p.end();
            im.save(QString::fromLocal8Bit(argv[3]));
            for (auto* t : w.findChildren<TileTabs*>())
                for (int i = 0; i < t->count(); ++i) std::printf("tab %d: %s  [%s]\n", i, qPrintable(t->tabBar()->tabText(i)), t->widget(i)->metaObject()->className());
            for (auto* si : w.findChildren<SpectrumImageTab*>())  // EDX lines that are not the automatic ones
                for (const auto& [z, l] : si->elementLines()) std::printf("EDX line: %s %s\n", qPrintable(Xray::symbol(z)), qPrintable(l));
            app.quit();
        });
        app.exec();
        return 0;
    }
    if (argc == 4 && QString(argv[1]) == "--opentest") {  // open a file through the real GUI path off-screen, list tabs, grab PNG
        QApplication app(argc, argv);
        Theme::apply(app);
        MainWindow w;
        w.resize(1600, 1000);  // not shown: the off-screen platform has no OpenGL; tabs are built all the same
        w.openPath(QString::fromLocal8Bit(argv[2]));
        if (qEnvironmentVariableIsSet("BV_MODULE")) {  // trigger menu actions by text prefix, '|'-separated, 300 ms apart
            const QStringList acts = qEnvironmentVariable("BV_MODULE").split('|');
            for (int k = 0; k < acts.size(); ++k)
                QTimer::singleShot(3000 + 300 * k, [&w, pre = acts[k]] {
                    for (QAction* a : w.findChildren<QAction*>())
                        if (a->text().startsWith(pre)) { std::printf("trigger: %s\n", qPrintable(a->text())); a->trigger(); break; }
                });
            QTimer::singleShot(5800, [&w] {
                for (auto* pt : w.findChildren<ParticleTab*>())
                    std::printf("particles: show %d, offset %.3f, %d objects\n", pt->showIndex(), pt->params()["bubbles"].toObject()["thr_offset"].toDouble(), pt->objectCount());
            });
        }
        QTimer::singleShot(6000, [&] {
            for (auto* t : w.findChildren<TileTabs*>())
                for (int i = 0; i < t->count(); ++i) {
                    std::printf("tab: %s\n", qPrintable(t->widget(i)->metaObject()->className()));
                    if (auto* st = qobject_cast<SignalTab*>(t->widget(i)); st && st->rawImage())
                        std::printf("     %dx%d  pixel %g m\n", st->rawImage()->width, st->rawImage()->height, st->rawImage()->scaleX);
                }
            if (QString(argv[3]).endsWith(".png")) w.grab().save(QString::fromLocal8Bit(argv[3]));
            app.quit();
        });
        app.exec();
        return 0;
    }
    if (argc >= 2 && QString(argv[1]) == "--exprtest") {  // expression engine + hand-made logs + plain CSV import (arg: optional CSV)
        struct C { const char* e; double t; double want; };
        const C cases[] = {{"1 + 2 * 3", 0, 7}, {"(1 + 2) * 3", 0, 9}, {"-2^2", 0, -4}, {"2^3^2", 0, 512}, {"10 % 4", 0, 2},
                           {"min(25 + 2*t, 1200)", 100, 225}, {"min(25 + 2*t, 1200)", 1000, 1200}, {"max(1, 5, 3)", 0, 5},
                           {"if(t < 10, 1, 2)", 5, 1}, {"if(t < 10, 1, 2)", 15, 2}, {"t >= 3 && t < 5", 4, 1}, {"!(t > 1) || 0", 0, 1},
                           {"ramp(t, 10, 20, 0, 100)", 15, 50}, {"ramp(t, 10, 20, 0, 100)", 25, 100}, {"interp(t, 0, 25, 60, 145, 120, 145)", 30, 85},
                           {"interp(t, 0, 25, 60, 145, 120, 145)", 500, 145}, {"steps(t, 0, 1, 10, 2, 20, 3)", 15, 2}, {"clamp(t, 0, 5)", 9, 5},
                           {"sqrt(16) + abs(-2) + floor(2.7) + 1e3", 0, 1008}, {"t_min * 60", 120, 120}, {"2*pi", 0, 2 * M_PI}};
        int bad = 0;
        for (const C& c : cases) {
            QString err;
            auto x = Expr::parse(c.e, {"t", "t_min"}, &err);
            const double vals[2] = {c.t, c.t / 60};
            const double got = x ? x->eval(vals) : std::nan("");
            const bool ok = x && std::fabs(got - c.want) < 1e-9;
            bad += !ok;
            std::printf("%-45s t=%-6g → %-10g %s\n", c.e, c.t, got, ok ? "ok" : qPrintable("WRONG, want " + QString::number(c.want) + " " + err));
        }
        for (const char* e : {"1 +", "foo(2)", "min()", "interp(t, 1, 2, 3)", "x * 2", "(1 + 2", "2 $ 3"}) {
            QString err;
            auto x = Expr::parse(e, {"t"}, &err);
            std::printf("error case %-20s → %s\n", e, x ? "ACCEPTED (bad)" : qPrintable(err));
            bad += bool(x);
        }
        InSitu::ExprLogDef d;
        d.t0 = -10; d.t1 = 700; d.dt = 0.5;
        d.channels = {{"Ion flux", "flux", "ions/cm²/s", "if(t >= 0 && t < 600, 1e12, 0)"}, {"Fluence", "fluence", "ions/cm²", "flux * 0 + 1e12 * clamp(t, 0, 600)"},
                      {"Dose", "dpa", "dpa", "fluence * 1e-15"}, {"Temperature", "T", "°C", "min(25 + 2*t, 1200)"}};
        QString err;
        auto log = InSitu::buildFromExpressions(d, &err);
        if (!log) { std::printf("build failed: %s\n", qPrintable(err)); return 1; }
        std::printf("expression log: %zu samples; at t=300: ", log->t.size());
        for (size_t c = 0; c < log->ch.size(); ++c) std::printf("%s ", qPrintable(log->ch[c].key + "=" + InSitu::formatValue(log->ch[c], log->at(int(c), 300))));
        InSitu::Label l; l.channels = QStringList{"T", "dpa", "fluence"};
        std::printf("\nlabel at t=300: %s\n", qPrintable(InSitu::labelLines(l, log.get(), 300, 300, 0, 1).join(" | ")));
        const QString js = d.toJson();
        InSitu::ExprLogDef d2;
        std::printf("json round trip: %s\n", InSitu::ExprLogDef::fromJson(js, d2) && d2.channels.size() == 4 && d2.channels[3].expr == d.channels[3].expr ? "ok" : "FAILED");
        d.channels.push_back({"Bad", "T", "", "1"});
        std::printf("duplicate symbol: %s\n", InSitu::buildFromExpressions(d, &err) ? "ACCEPTED (bad)" : qPrintable(err));
        if (argc >= 3) {
            auto c = InSitu::loadAxon(QString::fromLocal8Bit(argv[2]), &err);
            if (!c) std::printf("csv: %s\n", qPrintable(err));
            else {
                std::printf("csv: %s, %zu rows, %.1f s:", qPrintable(c->source), c->t.size(), c->duration());
                for (auto& ch : c->ch) std::printf(" %s[%s] key %s;", qPrintable(ch.name), qPrintable(ch.unit), qPrintable(ch.key));
                std::printf(" T(90 s) = %g\n", c->at(c->index("T"), 90));
            }
        }
        std::printf("%s\n", bad ? "SOME FAILED" : "all expression checks passed");
        return bad ? 1 : 0;
    }
    if (argc == 4 && QString(argv[1]) == "--exprdlg") {  // expression dialog off-screen: grab it + the hover tutorial, accept, print label
        QApplication app(argc, argv);
        QApplication::setApplicationName("OpenTEM-test");
        QApplication::setOrganizationName("OpenTEM-test");
        Theme::apply(app);
        QString err;
        auto mv = InSitu::Movie::open(QString::fromLocal8Bit(argv[2]), &err);
        if (!mv) return 1;
        auto* t = new InSituTab(std::shared_ptr<InSitu::Movie>(mv.release()));
        const QString out = QString::fromLocal8Bit(argv[3]);
        QTimer::singleShot(800, [&] {
            auto* dlg = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dlg) { std::printf("no dialog\n"); app.quit(); return; }
            // pick the "Irradiation" example
            for (auto* b : dlg->findChildren<QPushButton*>())
                if (b->text().startsWith("Examples") && b->menu())
                    for (QAction* a : b->menu()->actions()) if (a->text().startsWith("Irradiation: constant")) a->trigger();
            QApplication::processEvents();
            dlg->grab().save(out + "_dialog.png");
            QLabel tip;
            tip.setText(exprTutorialHtml());
            tip.setWordWrap(true);
            tip.setStyleSheet(Theme::css("QLabel { background: #1b2230; color: #e6ecf5; padding: 10px; border: 1px solid #3a4558; }"));
            tip.setFixedWidth(600);
            tip.adjustSize();
            tip.grab().save(out + "_tooltip.png");
            for (auto* bb : dlg->findChildren<QDialogButtonBox*>()) bb->button(QDialogButtonBox::Ok)->click();
        });
        t->showExpressionEditor();
        std::printf("label frame 0: %s\nlabel frame 2000: %s\n", qPrintable(t->labelText(0).join(" | ")), qPrintable(t->labelText(2000).join(" | ")));
        for (auto* c : t->findChildren<QCheckBox*>()) if (c->objectName().startsWith("lab") && c->objectName() != "labShow") std::printf("label option: %s\n", qPrintable(c->text()));
        delete t;
        return 0;
    }
    if (argc == 4 && QString(argv[1]) == "--insituui") {  // in situ workspace off-screen (never shown): times, sync, drift, 3 exports (env IS_DET=name, IS_SIDE=1, IS_FILTERS="id:k=v,…;id…", IS_FDRIFT=1)
        QApplication app(argc, argv);
        QApplication::setApplicationName("OpenTEM-test");  // keep the user's saved sync settings untouched
        QApplication::setOrganizationName("OpenTEM-test");
        QSettings().clear();  // test-only settings file: start every run from the same state
        Theme::apply(app);
        QString err;
        auto mv = InSitu::Movie::open(QString::fromLocal8Bit(argv[2]), &err);
        if (!mv) { std::printf("open failed: %s\n", qPrintable(err)); return 1; }
        const QString outDir = QString::fromLocal8Bit(argv[3]);
        QDir().mkpath(outDir);
        std::printf("detectors: %s (current %s)\n", qPrintable(mv->detectors.join(", ")), qPrintable(mv->detectorName()));
        auto* t = new InSituTab(std::shared_ptr<InSitu::Movie>(mv.release()));
        t->resize(1600, 1000);
        if (qEnvironmentVariableIsSet("IS_DET"))  // simultaneous detectors: show this one (name)
            if (auto* c = t->findChild<QComboBox*>("detCombo")) c->setCurrentIndex(c->findText(qEnvironmentVariable("IS_DET")));
        // filter chain, e.g. IS_FILTERS="gaussian:sigma=2;nlm:h=1.2" ; IS_FDRIFT=1 also tracks drift on filtered frames
        for (const QString& f : qEnvironmentVariable("IS_FILTERS").split(';', Qt::SkipEmptyParts)) {
            QVariantMap p;
            for (const QString& kv : f.section(':', 1).split(',', Qt::SkipEmptyParts)) p[kv.section('=', 0, 0)] = kv.section('=', 1).toDouble();
            t->addFilter(f.section(':', 0, 0), p);
        }
        if (qEnvironmentVariableIsSet("IS_FDRIFT"))
            for (auto* c : t->findChildren<QCheckBox*>()) if (c->text().startsWith("Also use the filters")) c->setChecked(true);
        if (qEnvironmentVariableIsSet("IS_SIDE"))  // export all detectors side by side
            if (auto* c = t->findChild<QComboBox*>("expDet")) c->setCurrentIndex(1);
        auto txt = [&](const char* name) { auto* l = t->findChild<QLabel*>(name); return l ? QTextDocumentFragment::fromHtml(l->text()).toPlainText() : QString("?"); };
        auto spin = [&](const char* name) { return t->findChild<QSpinBox*>(name); };
        int stage = 0;
        auto next = [&]() {
            ++stage;
            if (stage == 1) {  // after the time stamps
                std::printf("movie: %s\nsync: %s\n", qPrintable(txt("movieInfo")), qPrintable(txt("syncInfo")));
                for (int k : {0, 1770, 2990, 4051}) std::printf("label frame %d: %s\n", k, qPrintable(t->labelText(k).join(" | ")));
                if (qEnvironmentVariableIsSet("IS_UNIT")) {  // time unit 0 s, 1 min, 2 h: labels, readouts, screenshot, stop
                    t->findChild<QComboBox*>("labUnit")->setCurrentIndex(qEnvironmentVariableIntValue("IS_UNIT"));
                    if (auto* sl = t->findChild<QSlider*>()) sl->setValue(2990);
                    for (int k : {0, 2990}) std::printf("label frame %d: %s\n", k, qPrintable(t->labelText(k).join(" | ")));
                    std::printf("movie: %s\nsync: %s\nframe: %s\n", qPrintable(txt("movieInfo")), qPrintable(txt("syncInfo")), qPrintable(txt("frameInfo")));
                    for (auto* p : t->findChildren<XYPlot*>()) { std::printf("plot x axis: %s\n", qPrintable(p->xLabel())); break; }
                    std::fflush(stdout);
                    QTimer::singleShot(0, &app, [&] { app.quit(); });
                    return;
                }
                spin("expFrom")->setValue(1700);
                spin("expTo")->setValue(1900);
                spin("driftStep")->setValue(2);
                t->findChild<QPushButton*>("driftBtn")->click();
            } else if (stage == 2) {  // drift done → MP4, 50 %, 25 fps
                std::printf("drift: %s\napply: %d\n", qPrintable(txt("driftInfo")), int(t->findChild<QCheckBox*>("driftApply")->isChecked()));
                for (const char* n : {"labR", "labP"}) if (auto* c = t->findChild<QCheckBox*>(n)) c->setChecked(true); else std::printf("missing %s\n", n);
                t->findChild<QComboBox*>("labPos")->setCurrentIndex(3);
                t->findChild<QDoubleSpinBox*>("labSize")->setValue(4);
                t->findChild<QComboBox*>("expFormat")->setCurrentIndex(0);
                t->findChild<QComboBox*>("expRes")->setCurrentIndex(2);
                t->findChild<QDoubleSpinBox*>("expFps")->setValue(25);
                std::printf("export 1: %s\n", qPrintable(txt("expInfo")));
                qputenv("BV_EXPORT_PATH", (outDir + "/test_50pct_25fps.mp4").toLocal8Bit());
                t->findChild<QPushButton*>("expBtn")->click();
            } else if (stage == 3) {  // GIF 400 px, every 4th frame, 10 fps
                t->findChild<QComboBox*>("expFormat")->setCurrentIndex(2);
                t->findChild<QComboBox*>("expRes")->setCurrentIndex(4);
                spin("expWidth")->setValue(400);
                spin("expStep")->setValue(4);
                t->findChild<QDoubleSpinBox*>("expFps")->setValue(10);
                std::printf("export 2: %s\n", qPrintable(txt("expInfo")));
                qputenv("BV_EXPORT_PATH", (outDir + "/test_400px_10fps.gif").toLocal8Bit());
                t->findChild<QPushButton*>("expBtn")->click();
            } else if (stage == 4) {  // PNG frames, every 50th, full resolution
                t->findChild<QComboBox*>("expFormat")->setCurrentIndex(4);
                t->findChild<QComboBox*>("expRes")->setCurrentIndex(0);
                spin("expStep")->setValue(50);
                QDir().mkpath(outDir + "/frames");
                std::printf("export 3: %s\n", qPrintable(txt("expInfo")));
                qputenv("BV_EXPORT_PATH", (outDir + "/frames").toLocal8Bit());
                t->findChild<QPushButton*>("expBtn")->click();
            } else {
                app.quit();
            }
        };
        QObject::connect(t, &InSituTab::timesLoaded, &app, [&] { QTimer::singleShot(100, next); });
        QObject::connect(t, &InSituTab::driftFinished, &app, [&] { QTimer::singleShot(100, next); });
        QObject::connect(t, &InSituTab::exportFinished, &app, [&] { QTimer::singleShot(100, next); });
        QTimer::singleShot(15 * 60 * 1000, &app, [&] { std::printf("timeout\n"); app.quit(); });
        app.exec();
        delete t;
        return 0;
    }
    if (argc >= 3 && QString(argv[1]) == "--insitutest") {  // in situ core: times, AXON, sync, drift, label (env IS_F0, IS_F1, IS_STEP, IS_PNG)
        QGuiApplication g(argc, argv);
        QString err;
        QElapsedTimer tm; tm.start();
        auto mv = InSitu::Movie::open(QString::fromLocal8Bit(argv[2]), &err);
        if (!mv) { std::printf("open failed: %s\n", qPrintable(err)); return 1; }
        std::printf("%s: %s %dx%d, %d frames, provisional %.3f s/frame, start %s  (%lld ms)\n", qPrintable(mv->name), qPrintable(mv->kind), mv->width, mv->height,
                    mv->frames, mv->frames > 1 ? mv->times[1] : 0.0, qPrintable(mv->start.toString("yyyy-MM-dd hh:mm:ss")), tm.elapsed());
        tm.restart();
        mv->loadTimes([](int d, int n) { if (d % 1000 < 25) { std::printf("  times %d/%d\n", d, n); std::fflush(stdout); } return true; });
        std::printf("exact times: %d, duration %.2f s, %.2f fps, dropped %d  (%lld ms)\n", int(mv->timesExact), mv->duration(), mv->fps(), mv->dropped, tm.elapsed());
        const QStringList logs = InSitu::findLogs(mv->path);
        std::printf("logs found: %s\n", qPrintable(logs.join(" | ")));
        std::unique_ptr<InSitu::HeatLog> log;
        if (!logs.isEmpty()) log = InSitu::loadAxon(logs.first(), &err);
        if (log) {
            std::printf("log: %zu samples, %.1f s, start %s, cal %s, channels:", log->t.size(), log->duration(), qPrintable(log->start.toString("yyyy-MM-dd hh:mm:ss.zzz")), qPrintable(log->calibration));
            for (auto& c : log->ch) std::printf(" %s[%s]", qPrintable(c.key), qPrintable(c.unit));
            const double off = InSitu::clockOffset(*mv, *log);
            std::printf("\nclock offset: video starts at log time %.2f s\n", off);
            InSitu::Sync sy{off, off + mv->duration()};
            for (int k : {0, 1700, 1770, 2990, mv->frames - 1}) {
                const double lt = sy.logTime(mv->times[size_t(k)], mv->duration());
                std::printf("  frame %d: movie %.1f s, log %.1f s, T %s, R %s, I %s, P %s\n", k, mv->times[size_t(k)], lt,
                            qPrintable(InSitu::formatValue(log->ch[size_t(log->index("T"))], log->at(log->index("T"), lt))),
                            qPrintable(InSitu::formatValue(log->ch[size_t(log->index("R"))], log->at(log->index("R"), lt))),
                            qPrintable(InSitu::formatValue(log->ch[size_t(log->index("I"))], log->at(log->index("I"), lt))),
                            qPrintable(InSitu::formatValue(log->ch[size_t(log->index("P"))], log->at(log->index("P"), lt))));
            }
        } else std::printf("no log: %s\n", qPrintable(err));
        const int f0 = qEnvironmentVariableIntValue("IS_F0"), f1 = qEnvironmentVariableIsSet("IS_F1") ? qEnvironmentVariableIntValue("IS_F1") : std::min(mv->frames - 1, f0 + 100);
        InSitu::DriftOptions o;
        o.step = qEnvironmentVariableIsSet("IS_STEP") ? qEnvironmentVariableIntValue("IS_STEP") : 2;
        std::vector<QPointF> sh;
        tm.restart();
        if (!InSitu::estimateDrift(*mv, f0, f1, o, sh, {}, &err)) { std::printf("drift failed: %s\n", qPrintable(err)); return 1; }
        std::printf("drift %d..%d step %d (%lld ms):\n", f0, f1, o.step, tm.elapsed());
        for (int k = f0; k <= f1; k += std::max(1, (f1 - f0) / 10)) std::printf("  frame %d: (%.1f, %.1f)\n", k, sh[size_t(k)].x(), sh[size_t(k)].y());
        const QRect crop = InSitu::commonCrop(sh, mv->width, mv->height, f0, f1);
        std::printf("common crop: %d,%d %dx%d\n", crop.x(), crop.y(), crop.width(), crop.height());
        // check: corrected first and last frames should line up (residual shift ≈ 0)
        auto a = InSitu::applyDrift(*mv->frame(f0), sh[size_t(f0)], crop), b = InSitu::applyDrift(*mv->frame(f1), sh[size_t(f1)], crop);
        auto raw = InSitu::Movie::open(QString::fromLocal8Bit(argv[2]), &err);
        {
            std::vector<QPointF> r2;
            // residual: estimate drift between the two corrected frames via a 2-frame check
            InSitu::DriftOptions o2; o2.step = 1;
            QImage qa = Render::toQImage(*a, DisplayParams{Proc::autoLevels(*a).first, Proc::autoLevels(*a).second});
            QImage qb = Render::toQImage(*b, DisplayParams{Proc::autoLevels(*b).first, Proc::autoLevels(*b).second});
            if (qEnvironmentVariableIsSet("IS_PNG")) {
                QImage sheet(1200, 600, QImage::Format_RGB32);
                QPainter p(&sheet);
                p.drawImage(QRect(0, 0, 600, 600), qa);
                p.drawImage(QRect(600, 0, 600, 600), qb);
                InSitu::Label lab;
                lab.channels = QStringList{"T", "R", "P"};
                lab.frame = true;
                if (log) {
                    const double off = InSitu::clockOffset(*mv, *log);
                    InSitu::Sync sy{off, off + mv->duration()};
                    const double lt = sy.logTime(mv->times[size_t(f1)], mv->duration());
                    InSitu::drawLabel(p, QRectF(600, 0, 600, 600), lab, InSitu::labelLines(lab, log.get(), lt, mv->times[size_t(f1)], f1, mv->frames));
                }
                p.end();
                sheet.save(qEnvironmentVariable("IS_PNG"));
            }
        }
        return 0;
    }
    if (argc == 5 && QString(argv[1]) == "--insituscan") {  // movie: every Nth frame → time, mean, std, drift (phase correlation, 512² binned)
        QString err;
        auto emd = VeloxEmd::open(QString::fromLocal8Bit(argv[2]), &err);
        if (!emd) return 1;
        int idx = -1;
        for (int i = 0; i < int(emd->signalList().size()); ++i) if (emd->signalList()[size_t(i)].frames > 1) { idx = i; break; }
        if (idx < 0) return 1;
        const int step = std::atoi(argv[3]), nF = emd->signalList()[size_t(idx)].frames;
        const int N = 512;
        auto binned = [&](const ImageData& im) {
            std::vector<float> b(size_t(N) * N, 0.f);
            const int fx = im.width / N, fy = im.height / N;
            for (int y = 0; y < N * fy; ++y)
                for (int x = 0; x < N * fx; ++x) b[size_t(y / fy) * N + x / fx] += im.px[size_t(y) * im.width + x];
            double m = 0; for (float v : b) m += v; m /= b.size();
            for (auto& v : b) v -= float(m);
            // Hann window against edge artefacts
            for (int y = 0; y < N; ++y) for (int x = 0; x < N; ++x)
                b[size_t(y) * N + x] *= float((0.5 - 0.5 * std::cos(2 * M_PI * x / (N - 1))) * (0.5 - 0.5 * std::cos(2 * M_PI * y / (N - 1))));
            return b;
        };
        fftwf_complex* A = fftwf_alloc_complex(size_t(N) * (N / 2 + 1));
        fftwf_complex* Bc = fftwf_alloc_complex(size_t(N) * (N / 2 + 1));
        float* r = fftwf_alloc_real(size_t(N) * N);
        fftwf_plan pf = fftwf_plan_dft_r2c_2d(N, N, r, A, FFTW_ESTIMATE);
        fftwf_plan pb = fftwf_plan_dft_c2r_2d(N, N, Bc, r, FFTW_ESTIMATE);
        std::vector<std::complex<float>> prev;
        FILE* out = std::fopen(argv[4], "w");
        std::fprintf(out, "frame,t_s,mean,std,dx_px,dy_px,peak\n");
        double t0 = -1, cx = 0, cy = 0;
        for (int k = 0; k < nF; k += step) {
            auto im = emd->loadImage(idx, k);
            auto m = emd->frameMetadata(idx, k);
            double t = 0;
            for (auto it = m["CustomProperties"].begin(); it != m["CustomProperties"].end(); ++it)
                if (QString::fromStdString(it.key()).endsWith("TimeStamp")) t = QString::fromStdString(it.value().value("value", "")).toDouble() / 1e6;
            if (t0 < 0) t0 = t;
            double mean = 0, sd = 0;
            for (float v : im->px) mean += v; mean /= im->px.size();
            for (float v : im->px) sd += (v - mean) * (v - mean); sd = std::sqrt(sd / im->px.size());
            auto b = binned(*im);
            std::copy(b.begin(), b.end(), r);
            fftwf_execute(pf);
            std::vector<std::complex<float>> cur(reinterpret_cast<std::complex<float>*>(A), reinterpret_cast<std::complex<float>*>(A) + size_t(N) * (N / 2 + 1));
            double dx = 0, dy = 0, peak = 0;
            if (!prev.empty()) {
                for (size_t i = 0; i < cur.size(); ++i) {
                    auto c = prev[i] * std::conj(cur[i]);
                    float a = std::abs(c) + 1e-12f;
                    reinterpret_cast<std::complex<float>*>(Bc)[i] = c / a;
                }
                fftwf_execute(pb);
                int bi = 0; for (int i = 1; i < N * N; ++i) if (r[i] > r[bi]) bi = i;
                int py = bi / N, px = bi % N;
                peak = r[bi] / (double(N) * N);
                dx = (px > N / 2 ? px - N : px) * 4.0;  // back to full-resolution pixels
                dy = (py > N / 2 ? py - N : py) * 4.0;
                cx += dx; cy += dy;
            }
            prev = cur;
            std::fprintf(out, "%d,%.3f,%.2f,%.2f,%.1f,%.1f,%.3f\n", k, t - t0, mean, sd, cx, cy, peak);
            if (k % (step * 40) == 0) { std::printf("frame %d / %d\n", k, nF); std::fflush(stdout); }
        }
        std::fclose(out);
        return 0;
    }
    if (argc == 5 && QString(argv[1]) == "--framepng") {  // movie frames (comma list) → one contact sheet PNG
        QGuiApplication g(argc, argv);
        QString err;
        auto emd = VeloxEmd::open(QString::fromLocal8Bit(argv[2]), &err);
        if (!emd) return 1;
        int idx = 0;
        for (int i = 0; i < int(emd->signalList().size()); ++i) if (emd->signalList()[size_t(i)].frames > 1) idx = i;
        const QStringList fr = QString(argv[3]).split(',');
        const int T = 400;
        QImage sheet(T * std::min<int>(4, fr.size()), (T + 24) * ((fr.size() + 3) / 4), QImage::Format_RGB32);
        sheet.fill(Qt::black);
        QPainter p(&sheet);
        p.setPen(Qt::white);
        for (int i = 0; i < fr.size(); ++i) {
            auto im = emd->loadImage(idx, fr[i].toInt());
            DisplayParams d;
            auto lv = Proc::autoLevels(*im, 0.5, 99.5);
            d.vmin = lv.first; d.vmax = lv.second;
            QImage q = Render::toQImage(*im, d).scaled(T, T, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            p.drawImage((i % 4) * T, (i / 4) * (T + 24) + 24, q);
            p.drawText((i % 4) * T + 6, (i / 4) * (T + 24) + 17, QString("frame %1").arg(fr[i]));
        }
        p.end();
        sheet.save(QString::fromLocal8Bit(argv[4]));
        return 0;
    }
    if (argc == 4 && QString(argv[1]) == "--readspeed") {  // time N consecutive frame reads + chunk layout
        QString err;
        auto emd = VeloxEmd::open(QString::fromLocal8Bit(argv[2]), &err);
        int idx = 0;
        for (int i = 0; i < int(emd->signalList().size()); ++i) if (emd->signalList()[size_t(i)].frames > 1) idx = i;
        hid_t f = H5Fopen(argv[2], H5F_ACC_RDONLY, H5P_DEFAULT);
        hid_t d = H5Dopen2(f, (emd->signalList()[size_t(idx)].path + "/Data").c_str(), H5P_DEFAULT);
        hid_t pl = H5Dget_create_plist(d);
        hsize_t ch[4] = {0, 0, 0, 0};
        int r = H5Pget_layout(pl) == H5D_CHUNKED ? H5Pget_chunk(pl, 4, ch) : 0;
        hid_t t = H5Dget_type(d);
        std::printf("chunk rank %d: %llu %llu %llu  type size %zu  filters %d\n", r, (unsigned long long)ch[0], (unsigned long long)ch[1], (unsigned long long)ch[2], H5Tget_size(t), H5Pget_nfilters(pl));
        {
            const int n = std::atoi(argv[3]);
            hid_t sp = H5Dget_space(d);
            std::vector<uint16_t> buf(2048 * 2048);
            hsize_t cnt = buf.size();
            hid_t ms = H5Screate_simple(1, &cnt, nullptr);
            QElapsedTimer tm; tm.start();
            for (int k = 0; k < n; ++k) {
                hsize_t st[3] = {0, 0, hsize_t(1000 + k)}, c[3] = {2048, 2048, 1};
                H5Sselect_hyperslab(sp, H5S_SELECT_SET, st, nullptr, c, nullptr);
                H5Dread(d, H5T_NATIVE_UINT16, ms, sp, H5P_DEFAULT, buf.data());
            }
            std::printf("native uint16 read: %.1f ms/frame\n", tm.elapsed() / double(n));
            auto fast = emd->loadImage(idx, 1000 + n - 1);
            size_t diff = 0;
            for (size_t i = 0; i < buf.size(); ++i) diff += fast->px[i] != float(buf[i]);
            std::printf("direct vs HDF5 read of frame %d: %zu differing pixels\n", 1000 + n - 1, diff);
            for (size_t i = 0, shown = 0; i < buf.size() && shown < 6; ++i) if (fast->px[i] != float(buf[i])) { std::printf("   px %zu (x %zu y %zu): direct %g  hdf5 %u\n", i, i % 2048, i / 2048, fast->px[i], buf[i]); ++shown; }
        }
        H5Dclose(d); H5Fclose(f);
        const int n = std::atoi(argv[3]);
        QElapsedTimer tm; tm.start();
        for (int k = 0; k < n; ++k) emd->loadImage(idx, 2000 + k);
        std::printf("%d frames: %.1f ms/frame\n", n, tm.elapsed() / double(n));
        tm.restart();
        for (int k = 0; k < n; ++k) emd->frameMetadata(idx, 2000 + k);
        std::printf("metadata: %.1f ms/frame\n", tm.elapsed() / double(n));
        return 0;
    }
    if (argc >= 3 && QString(argv[1]) == "--emdinfo") {  // signals + metadata leaves matching a pattern (env EMD_GREP)
        QString err;
        auto emd = VeloxEmd::open(QString::fromLocal8Bit(argv[2]), &err);
        if (!emd) { std::printf("open failed: %s\n", qPrintable(err)); return 1; }
        const QRegularExpression rx(qEnvironmentVariable("EMD_GREP", "."), QRegularExpression::CaseInsensitiveOption);
        for (const auto& s : emd->signalList()) {
            std::printf("signal '%s' kind %d  %dx%d  frames %d  path %s\n", qPrintable(s.title), int(s.kind), s.width, s.height, s.frames, s.path.c_str());
            std::function<void(const nlohmann::json&, const std::string&)> walk = [&](const nlohmann::json& j, const std::string& p) {
                if (j.is_object()) for (auto it = j.begin(); it != j.end(); ++it) walk(it.value(), p + "/" + it.key());
                else if (j.is_array()) { for (size_t i = 0; i < j.size() && i < 8; ++i) walk(j[i], p + "[" + std::to_string(i) + "]"); }
                else if (rx.match(QString::fromStdString(p)).hasMatch()) std::printf("   %s = %s\n", p.c_str(), j.dump().substr(0, 160).c_str());
            };
            walk(s.meta, "");
            if (s.frames > 1 && qEnvironmentVariableIsSet("EMD_FRAMES")) {  // per-frame camera timestamps
                const int idx = int(&s - &emd->signalList()[0]);
                QElapsedTimer tm; tm.start();
                double t0 = 0;
                for (const QString& fs : qEnvironmentVariable("EMD_FRAMES").split(',')) {
                    int k = fs == "last" ? s.frames - 1 : fs.toInt();
                    auto m = emd->frameMetadata(idx, k);
                    QString ts;
                    if (m.contains("CustomProperties"))
                        for (auto it = m["CustomProperties"].begin(); it != m["CustomProperties"].end(); ++it)
                            if (QString::fromStdString(it.key()).endsWith("TimeStamp")) ts = QString::fromStdString(it.value().value("value", ""));
                    double t = ts.toDouble() / 1e6;
                    if (k == 0) t0 = t;
                    std::printf("   frame %d  TimeStamp %s  (t = %.3f s)  FrameID %s\n", k, qPrintable(ts), t - t0,
                                m.contains("CustomProperties") ? m["CustomProperties"].value("Detectors[BM-Ceta].FrameID", nlohmann::json::object()).value("value", "").c_str() : "");
                }
                std::printf("   (%lld ms)\n", tm.elapsed());
            }
        }
        return 0;
    }
    if (argc == 4 && QString(argv[1]) == "--emd2dm") {  // test helper: first image of an .emd → minimal .dm3
        QString err;
        auto emd = VeloxEmd::open(QString::fromLocal8Bit(argv[2]), &err);
        if (!emd) return 1;
        ImagePtr img;
        for (int i = 0; i < int(emd->signalList().size()) && !img; ++i) img = emd->loadImage(i, 0);
        if (!img) return 1;
        QByteArray b;
        auto be32 = [&](quint32 v) { char c[4]; qToBigEndian(v, c); b.append(c, 4); };
        auto le32 = [&](quint32 v) { char c[4]; qToLittleEndian(v, c); b.append(c, 4); };
        auto label = [&](int kind, const QByteArray& l) { b.append(char(kind)); char c[2]; qToBigEndian(quint16(l.size()), c); b.append(c, 2); b.append(l); };
        auto group = [&](const QByteArray& l, quint32 n) { label(20, l); b.append('\0'); b.append('\0'); be32(n); };
        auto f32 = [&](const QByteArray& l, float v) { label(21, l); b.append("%%%%"); be32(1); be32(6); quint32 u; std::memcpy(&u, &v, 4); le32(u); };
        auto i32 = [&](const QByteArray& l, qint32 v) { label(21, l); b.append("%%%%"); be32(1); be32(3); le32(quint32(v)); };
        auto u16s = [&](const QByteArray& l, const QString& t) { label(21, l); b.append("%%%%"); be32(3); be32(20); be32(4); be32(quint32(t.size()));
                                                                 for (QChar ch : t) { char c[2]; qToLittleEndian(quint16(ch.unicode()), c); b.append(c, 2); } };
        const bool rec = img->reciprocal;
        const double sc = rec ? img->scaleX * 1e-9 : img->scaleX * 1e9;
        const QString unit = rec ? "1/nm" : "nm";
        b.append('\0'); b.append('\0'); be32(1);  // root
        group("ImageList", 1);
        group("", 3);
        group("ImageData", 4);
        group("Calibrations", 1);
        group("Dimension", 2);
        for (int k = 0; k < 2; ++k) { group("", 3); f32("Origin", 0); f32("Scale", float(sc)); u16s("Units", unit); }
        label(21, "Data"); b.append("%%%%"); be32(3); be32(20); be32(6); be32(quint32(img->px.size()));
        for (float v : img->px) { quint32 u; std::memcpy(&u, &v, 4); le32(u); }
        i32("DataType", 2);
        group("Dimensions", 2); i32("", img->width); i32("", img->height);
        group("ImageTags", 1);
        group("Microscope Info", 1);
        f32("Voltage", 200000.f);
        u16s("Name", "converted test pattern");
        QByteArray out; { char c[4]; qToBigEndian(quint32(3), c); out.append(c, 4); qToBigEndian(quint32(b.size() + 4), c); out.append(c, 4); qToBigEndian(quint32(1), c); out.append(c, 4); }
        out += b;
        QFile f(QString::fromLocal8Bit(argv[3]));
        if (!f.open(QIODevice::WriteOnly)) return 1;
        f.write(out);
        std::printf("wrote %dx%d, %g %s/px\n", img->width, img->height, sc, qPrintable(unit));
        return 0;
    }
    if (argc == 4 && QString(argv[1]) == "--eelsui") {  // EELS workspace off-screen (never shown): align, thickness, deconvolution, edges,
        // screenshot. env EELS_COMP (TiO2), EELS_RHO (4.23), EELS_EDGES ("Ti O Al"), EELS_MAP (map shown in the shot), EELS_ROW (edge row)
        QApplication app(argc, argv);
        QApplication::setApplicationName("OpenTEM-test");
        QApplication::setOrganizationName("OpenTEM-test");
        Theme::apply(app);
        QString err;
        auto dm = GatanDM::open(QString::fromLocal8Bit(argv[2]), &err);
        if (!dm || dm->eels.isEmpty()) { std::printf("no EELS data: %s\n", qPrintable(err)); return 1; }
        EelsTab t(dm->eels, QFileInfo(QString::fromLocal8Bit(argv[2])).fileName());
        t.resize(1700, 1050);
        t.setAttribute(Qt::WA_DontShowOnScreen);
        QElapsedTimer tm;
        tm.start();
        t.alignZlp();
        std::printf("align: %lld ms\n", tm.restart());
        t.setMaterial(qEnvironmentVariable("EELS_COMP", "TiO2"), qEnvironmentVariable("EELS_RHO", "4.23").toDouble(), true);
        t.computeThickness();
        std::printf("thickness: %lld ms  %s\n", tm.restart(), qPrintable(t.thicknessSummary()));
        t.setMaterial(qEnvironmentVariable("EELS_COMP", "TiO2"), 0, false);
        t.computeThickness();
        std::printf("thickness (Malis): %s\n", qPrintable(t.thicknessSummary()));
        t.setMaterial(qEnvironmentVariable("EELS_COMP", "TiO2"), qEnvironmentVariable("EELS_RHO", "4.23").toDouble(), true);
        t.computeThickness();
        t.runFourierLogSI();
        t.runFourierRatioSI();
        std::printf("deconvolution: %lld ms\n", tm.restart());
        if (qEnvironmentVariable("EELS_EDGES") == "auto") {  // automatic search on the whole scan, then add the ticked ones
            t.setSpectrumItem(0);
            std::printf("auto search: %d rises\n", t.findEdgesAuto());
            for (const QString& l : t.foundSummary()) std::printf("  %s\n", qPrintable(l));
            std::printf("added %d element(s)\n", t.addFoundEdges());
        } else
            t.addElements(qEnvironmentVariable("EELS_EDGES", "Ti O Al"));
        t.computeEdgeMaps();
        std::printf("edges: %lld ms  %s\nmaps: %s\n", tm.restart(), qPrintable(t.edgeSummary()), qPrintable(t.mapNames().join(" | ")));
        t.setSpectrumItem(0);
        t.selectEdgeRow(qEnvironmentVariableIntValue("EELS_ROW"));
        if (qEnvironmentVariableIsSet("EELS_PX")) {
            const auto xy = qEnvironmentVariable("EELS_PX").split(',');
            t.selectPixel(xy.value(0).toInt(), xy.value(1).toInt());
        }
        if (qEnvironmentVariableIsSet("EELS_ROI")) {  // x,y,w,h: region selection (mean spectrum, its t/λ and t)
            const auto r = qEnvironmentVariable("EELS_ROI").split(',');
            t.selectRegion(QRect(r.value(0).toInt(), r.value(1).toInt(), r.value(2).toInt(), r.value(3).toInt()));
        }
        if (qEnvironmentVariableIsSet("EELS_ITEM")) t.setSpectrumItem(qEnvironmentVariableIntValue("EELS_ITEM"));
        if (qEnvironmentVariableIsSet("EELS_LOG"))
            for (auto* c : t.findChildren<QCheckBox*>()) if (c->text() == "Log scale") c->setChecked(true);
        if (qEnvironmentVariableIsSet("EELS_XR")) {  // plot energy range "a,b"
            const auto r = qEnvironmentVariable("EELS_XR").split(',');
            for (auto* pl : t.findChildren<XYPlot*>()) pl->setXRange(r.value(0).toDouble(), r.value(1).toDouble());
        }
        if (qEnvironmentVariableIsSet("EELS_SSD")) t.setShowSsd(true);
        t.showMap(qEnvironmentVariable("EELS_MAP", "Thickness (nm)"));
        if (qEnvironmentVariableIsSet("EELS_SPLIT")) {  // two maps: EELS_SPLIT=<right map name>
            t.setSplit(true);
            t.showMap2(qEnvironmentVariable("EELS_SPLIT"));
        }
        for (auto& [k, v] : t.properties()) std::printf("  %s: %s\n", qPrintable(k), qPrintable(v));
        if (qEnvironmentVariableIsSet("EELS_FOUNDROW")) {  // select a row of the automatic search (zooms the plot to it)
            for (auto* tw : t.findChildren<QTableWidget*>())
                if (tw->columnCount() == 3) { tw->selectRow(qEnvironmentVariableIntValue("EELS_FOUNDROW")); break; }
        }
        t.show();
        QTimer::singleShot(300, [&] {
            if (qEnvironmentVariableIsSet("EELS_SCROLLEND"))  // side panel scrolled to the bottom (edges) for the manual
                for (auto* sa : t.findChildren<QScrollArea*>()) sa->verticalScrollBar()->setValue(sa->verticalScrollBar()->maximum());
            QImage im = t.grab().toImage().convertToFormat(QImage::Format_RGB32);
            QPainter p(&im);
            for (ImageView* v : t.findChildren<ImageView*>())
                if (v->isVisibleTo(&t) && v->width() > 4 && v->height() > 4) p.drawImage(v->mapTo(&t, QPoint(0, 0)), v->renderSoftware());
            p.end();
            im.save(QString::fromLocal8Bit(argv[3]));
            app.quit();
        });
        app.exec();
        return 0;
    }
    if (argc == 4 && QString(argv[1]) == "--eftemui") {  // EFTEM thickness from EFTEM-like images cut from a dual-EELS SI:
        // unfiltered (whole low loss) and zero-loss (slit EFTEM_SLIT eV, default 10, centred on 0 after ZLP alignment).
        // Writes <out>_dialog.png (EFTEM dialog), <out>_compare.png (EELS vs EFTEM t/λ), prints statistics. env EFTEM_LAMBDA (nm)
        QApplication app(argc, argv);
        QApplication::setApplicationName("OpenTEM-test");
        QApplication::setOrganizationName("OpenTEM-test");
        Theme::apply(app);
        QString err;
        auto dm = GatanDM::open(QString::fromLocal8Bit(argv[2]), &err);
        Eels::DataPtr ll;
        for (auto& d : dm ? dm->eels : QList<Eels::DataPtr>{}) if (d->lowLoss && d->pixels() > 1) ll = std::make_shared<Eels::Data>(*d);
        if (!ll) { std::printf("no low-loss SI: %s\n", qPrintable(err)); return 1; }
        Eels::shiftSpectra(*ll, Eels::zlpMap(*ll));
        const double slit = qEnvironmentVariableIsSet("EFTEM_SLIT") ? qEnvironmentVariable("EFTEM_SLIT").toDouble() : 10.0;
        const double lam = qEnvironmentVariableIsSet("EFTEM_LAMBDA") ? qEnvironmentVariable("EFTEM_LAMBDA").toDouble() : 153.2;
        auto unf = Eels::windowImage(*ll, ll->e0, ll->energy(ll->n - 1) + ll->de);
        auto zl = Eels::windowImage(*ll, -slit / 2, slit / 2);
        unf->title = "Unfiltered";
        zl->title = QString("Zero-loss (%1 eV slit)").arg(slit, 0, 'f', 0);
        EftemDialog dlg({{"Unfiltered image", unf}, {QString("Zero-loss image, %1 eV slit").arg(slit, 0, 'f', 0), zl}});
        dlg.setAttribute(Qt::WA_DontShowOnScreen);
        if (auto* m = dlg.findChildren<QComboBox*>().value(0)) m->setCurrentIndex(2);
        auto combos = dlg.findChildren<QComboBox*>();
        if (combos.size() >= 3) { combos[1]->setCurrentIndex(0); combos[2]->setCurrentIndex(1); }
        for (auto* sp : dlg.findChildren<QDoubleSpinBox*>()) if (sp->suffix() == " nm") sp->setValue(lam);
        dlg.resize(620, dlg.sizeHint().height());
        dlg.show();
        const QString out = QString::fromLocal8Bit(argv[3]);
        QTimer::singleShot(200, [&] {
            dlg.grab().save(out + "_dialog.png");
            for (auto* b : dlg.findChildren<QPushButton*>()) if (b->text().startsWith("Compute")) b->click();
            const auto res = dlg.results();
            auto lr = Eels::logRatio(*ll);
            auto stat = [](const std::vector<float>& v) {
                double m = 0; for (float x : v) m += x; m /= double(v.size());
                double sd = 0; for (float x : v) sd += (x - m) * (x - m); return std::pair{m, std::sqrt(sd / double(v.size()))};
            };
            const auto [me, se] = stat(lr.tOverLambda);
            std::printf("EELS  t/λ %.3f ± %.3f  → t %.1f ± %.1f nm\n", me, se, me * lam, se * lam);
            if (res.size() < 2) { std::printf("EFTEM: no result\n"); app.quit(); return; }
            const auto [mf, sf] = stat(res[0]->px);
            std::vector<float> diff(lr.tOverLambda.size());
            for (size_t i = 0; i < diff.size(); ++i) diff[i] = res[0]->px[i] - lr.tOverLambda[i];
            const auto [md, sdd] = stat(diff);
            std::printf("EFTEM t/λ %.3f ± %.3f  → t %.1f ± %.1f nm   (%s, %s)\nEFTEM − EELS per pixel: %.3f ± %.3f\n", mf, sf, mf * lam, sf * lam,
                        qPrintable(res[0]->title), qPrintable(res[1]->title), md, sdd);
            // EELS and EFTEM at each slit of EFTEM_SLITS (default "10,20") side by side, same colour scale (viridis), ×5
            std::vector<std::pair<QString, std::vector<float>>> panels{{"EELS (log-ratio)", lr.tOverLambda}};
            for (const QString& w : qEnvironmentVariable("EFTEM_SLITS", "10,20").split(',')) {
                const double sw = w.toDouble();
                auto z = Eels::windowImage(*ll, -sw / 2, sw / 2);
                auto r = Eels::eftemLogRatio(*unf, *z);
                const auto [m2, s2] = stat(r->px);
                std::printf("EFTEM slit %4.0f eV: t/λ %.3f ± %.3f (EELS %.3f)\n", sw, m2, s2, me);
                panels.push_back({QString("EFTEM, %1 eV slit").arg(sw, 0, 'f', 0), r->px});
            }
            float lo = 1e9f, hi = -1e9f;
            for (auto& [n, v] : panels) for (float x : v) { lo = std::min(lo, x); hi = std::max(hi, x); }
            DisplayParams dp;
            dp.vmin = lo; dp.vmax = hi; dp.colormap = 4;
            const int k = 5, W = ll->w * k, H = ll->h * k, pad = 30, top = 60, bar = 26, np = int(panels.size());
            QImage fig(np * W + (np + 1) * pad, top + H + pad + bar + 60, QImage::Format_RGB32);
            fig.fill(QColor(255, 255, 255));
            QPainter p(&fig);
            QFont f("Roboto Condensed");
            f.setPixelSize(30); f.setBold(true);
            p.setFont(f);
            p.setPen(Qt::black);
            for (int i = 0; i < np; ++i) {
                const int x0 = pad + i * (W + pad);
                const auto [m3, s3] = stat(panels[size_t(i)].second);
                p.drawText(QRect(x0, 10, W, top - 10), Qt::AlignCenter, panels[size_t(i)].first);
                p.drawImage(QRect(x0, top, W, H), Render::toQImage(*Eels::mapImage(*ll, panels[size_t(i)].second, "t/λ"), dp));
                QFont g = f; g.setPixelSize(26); p.setFont(g);
                p.fillRect(QRect(x0 + 8, top + H - 44, 200, 36), QColor(0, 0, 0, 150));
                p.setPen(Qt::white);
                p.drawText(QRect(x0 + 8, top + H - 44, 200, 36), Qt::AlignCenter, QString("mean %1").arg(m3, 0, 'f', 3));
                p.setPen(Qt::black);
                p.setFont(f);
            }
            ImageData ramp; ramp.width = 512; ramp.height = 1; ramp.px.resize(512);
            for (int i = 0; i < 512; ++i) ramp.px[size_t(i)] = lo + (hi - lo) * float(i) / 511.f;
            const QRect br(pad, top + H + pad, np * W + (np - 1) * pad, bar);
            p.drawImage(br, Render::toQImage(ramp, dp));
            p.drawRect(br.adjusted(0, 0, -1, -1));
            f.setPixelSize(26); f.setBold(false); p.setFont(f);
            p.drawText(QRect(pad, br.bottom() + 6, 300, 40), Qt::AlignLeft | Qt::AlignTop, QString::number(lo, 'f', 2));
            p.drawText(QRect(br.right() - 300, br.bottom() + 6, 300, 40), Qt::AlignRight | Qt::AlignTop, QString::number(hi, 'f', 2));
            p.drawText(QRect(pad, br.bottom() + 6, br.width(), 40), Qt::AlignHCenter | Qt::AlignTop, "t/λ");
            p.end();
            fig.save(out + "_compare.png");
            app.quit();
        });
        app.exec();
        return 0;
    }
    if (argc >= 3 && QString(argv[1]) == "--eelstest") {  // EELS core on a DM file; env EELS_OUT=dir (raw .f32 maps + CSV spectra),
        // EELS_EDGES="Ti L2,3;O K;Al K", EELS_COMP=TiO2, EELS_RHO=4.23, EELS_ALIGN=0|1, EELS_METHOD=0|1 (log-LSQ | two-area)
        QGuiApplication g(argc, argv);
        QString err;
        auto dm = GatanDM::open(QString::fromLocal8Bit(argv[2]), &err);
        if (!dm) { std::printf("open failed: %s\n", qPrintable(err)); return 1; }
        const QString out = qEnvironmentVariable("EELS_OUT");
        if (!out.isEmpty()) QDir().mkpath(out);
        auto writeF32 = [&](const QString& name, const std::vector<float>& v) {
            if (out.isEmpty()) return;
            QFile f(out + "/" + name);
            if (f.open(QIODevice::WriteOnly)) f.write(reinterpret_cast<const char*>(v.data()), qint64(v.size() * sizeof(float)));
        };
        auto writeCsv = [&](const QString& name, const std::vector<double>& x, const std::vector<std::vector<double>>& ys) {
            if (out.isEmpty()) return;
            QFile f(out + "/" + name);
            if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return;
            for (size_t i = 0; i < x.size(); ++i) {
                QString l = QString::number(x[i], 'g', 9);
                for (auto& y : ys) l += "," + QString::number(i < y.size() ? y[i] : std::nan(""), 'g', 9);
                f.write((l + "\n").toUtf8());
            }
        };
        auto stats = [](const std::vector<float>& v) {
            double s = 0, mn = 1e300, mx = -1e300; int k = 0;
            for (float x : v) if (std::isfinite(x)) { s += x; mn = std::min(mn, double(x)); mx = std::max(mx, double(x)); ++k; }
            return QString("mean %1  min %2  max %3  (%4 px)").arg(k ? s / k : 0, 0, 'g', 6).arg(mn, 0, 'g', 6).arg(mx, 0, 'g', 6).arg(k);
        };
        Eels::DataPtr ll, hl;
        for (auto& e : dm->eels) {
            const Eels::Microscope m = Eels::microscopeFrom(e->meta.get());
            std::printf("EELS '%s'  %d×%d×%d  E %.3f … %.3f eV (%.4f eV/ch)  %s  exposure %.4g s  E0 %.0f kV α %.2f β %.2f mrad\n",
                        qPrintable(e->name), e->w, e->h, e->n, e->e0, e->energy(e->n - 1), e->de, e->lowLoss ? "low loss" : "core loss",
                        e->exposure, m.e0keV, m.alpha, m.beta);
            if (e->pixels() > 1) (e->lowLoss ? ll : hl) = e;
        }
        QElapsedTimer t;
        const int method = qEnvironmentVariableIntValue("EELS_METHOD");
        if (ll) {
            t.start();
            auto z = Eels::zlpMap(*ll);
            std::printf("ZLP position: %s  (%lld ms)\n", qPrintable(stats(z)), t.elapsed());
            writeF32("zlp.f32", z);
            const auto sumll = ll->sum();
            std::printf("ZLP FWHM (sum spectrum): %.3f eV\n", Eels::zlpFwhm(sumll.data(), ll->n, ll->e0, ll->de));
            if (qEnvironmentVariable("EELS_ALIGN", "1") == "1") {
                t.start();
                Eels::shiftSpectra(*ll, z);
                if (hl) Eels::shiftSpectra(*hl, z);
                auto z2 = Eels::zlpMap(*ll);
                std::printf("after alignment: ZLP %s  (%lld ms)\n", qPrintable(stats(z2)), t.elapsed());
            }
            t.start();
            auto lr = Eels::logRatio(*ll);
            std::printf("t/λ: %s  (%lld ms)\nthreshold: %s\n", qPrintable(stats(lr.tOverLambda)), t.elapsed(), qPrintable(stats(lr.threshold)));
            writeF32("tl.f32", lr.tOverLambda);
            writeF32("thr.f32", lr.threshold);
            const auto m = Eels::microscopeFrom(ll->meta.get());
            const auto comp = Eels::parseComposition(qEnvironmentVariable("EELS_COMP", "TiO2"));
            const double zeff = Eels::zeffMalis(comp);
            const double rho = qEnvironmentVariable("EELS_RHO", "4.23").toDouble();
            std::printf("composition %s → Z_eff %.3f; λ Malis %.2f nm (β %.2f mrad); λ Iakoubovskii %.2f nm (ρ %.3f), angular correction ×%.4f; mixture density %.3f\n",
                        qPrintable(comp.ok() ? comp.describe() : comp.error), zeff, Eels::mfpMalis(m.e0keV, m.beta, zeff), m.beta,
                        Eels::mfpIakoubovskii(rho, m.e0keV), rho, Eels::iakoubovskiiAngularCorrection(rho, m.e0keV, m.alpha, m.beta), Eels::densityMixture(comp));
            for (const char* c : {"Ti-6Al-4V", "Al2O3", "Fe 70 Cr 18 Ni 12", "Ca(OH)2", "(Ti0.5Al0.5)N", "Xx2O"}) {
                auto cc = Eels::parseComposition(c);
                std::printf("  parse '%s': %s  Z_eff %.3f  ρ_mix %.3f\n", c, qPrintable(cc.ok() ? cc.describe() : cc.error), Eels::zeffMalis(cc), Eels::densityMixture(cc));
            }
            // Fourier-log of the sum spectrum
            const auto sum = ll->sum();
            double I0 = 0;
            t.start();
            const auto ssd = Eels::fourierLog(sum, ll->e0, ll->de, false, &I0);
            std::printf("Fourier-log (sum): I0 %.6g, t/λ(sum) %.4f  (%lld ms)\n", I0, Eels::logRatioSpectrum(sum, ll->e0, ll->de), t.elapsed());
            writeCsv("ll_sum_flog.csv", ll->axis(), {sum, ssd});
            t.start();
            auto fsi = Eels::fourierLogSI(*ll);
            std::printf("Fourier-log SI: %lld ms\n", t.elapsed());
            if (fsi) writeCsv("ll_px_40_45_flog.csv", ll->axis(), {ll->spectrum(40, 45), fsi->spectrum(40, 45)});
        }
        if (hl) {
            QStringList edges = qEnvironmentVariable("EELS_EDGES", "Ti L2,3;O K;Al K").split(';', Qt::SkipEmptyParts);
            const auto sum = hl->sum();
            auto printFound = [](const char* what, const std::vector<Eels::EdgeCandidate>& f) {
                std::printf("auto edges (%s):\n", what);
                for (auto& c : f) {
                    std::printf("  %7.1f eV (peak %7.1f, w %4.1f)  %6.1fσ  jump %.3f  best %.3f :", c.energy, c.peak, c.width, c.significance, c.jump, c.best);
                    for (auto& [e, sc] : c.matches) std::printf("  %s %.0f (%.2f)", qPrintable(e.label()), e.onset, sc);
                    std::printf("\n");
                }
            };
            const double sens = qEnvironmentVariable("EELS_SENS", "6").toDouble();
            QElapsedTimer ft; ft.start();
            printFound("HL sum", Eels::findEdges(sum, hl->e0, hl->de, sens));
            std::printf("  (%lld ms)\n", ft.elapsed());
            printFound("HL pixel 40,45", Eels::findEdges(hl->spectrum(40, 45), hl->e0, hl->de, sens));
            {   // 5×5 region
                auto r = hl->sum(QRect(30, 30, 5, 5));
                printFound("HL 5x5 region", Eels::findEdges(r, hl->e0, hl->de, sens));
            }
            std::printf("edges in %.0f–%.0f eV: ", hl->e0, hl->energy(hl->n - 1));
            int shown = 0;
            for (const auto& e : Eels::edgesIn(hl->e0, hl->energy(hl->n - 1))) if (shown++ < 400) std::printf("%s %.0f, ", qPrintable(e.label()), e.onset);
            std::printf("\n");
            for (const QString& ed : edges) {
                const int z = Xray::zOf(ed.section(' ', 0, 0));
                Eels::Edge edge;
                for (auto& e : Eels::edgesOf(z)) if (e.shell == ed.section(' ', 1)) edge = e;
                if (!edge.z) { std::printf("no edge %s\n", qPrintable(ed)); continue; }
                std::vector<double> others;
                for (const QString& o2 : edges)
                    for (auto& e2 : Eels::edgesOf(Xray::zOf(o2.section(' ', 0, 0)))) if (e2.shell == o2.section(' ', 1)) others.push_back(e2.onset);
                const auto w = Eels::defaultWindows(edge, hl->e0, hl->energy(hl->n - 1), others);
                t.start();
                auto r = Eels::edgeMap(*hl, w, Eels::BgMethod(method));
                std::vector<double> bg;
                Eels::PowerLaw p;
                const double I = Eels::edgeSpectrum(sum, hl->e0, hl->de, w, Eels::BgMethod(method), &bg, &p);
                std::printf("%s (onset %.1f eV): bg %.1f–%.1f, signal %.1f–%.1f eV; sum spectrum: r %.4f, I %.6g\n   map: %s  (%lld ms)\n   jump: %s\n",
                            qPrintable(edge.label()), edge.onset, w.bg0, w.bg1, w.sig0, w.sig1, p.r, I, qPrintable(stats(r.signal)), t.elapsed(), qPrintable(stats(r.jump)));
                QString tag = edge.label(); tag.replace(' ', '_').replace(',', "");
                writeF32("map_" + tag + ".f32", r.signal);
                writeCsv("hl_sum_" + tag + ".csv", hl->axis(), {sum, bg});
                // EFTEM three-window from SI slices (two pre-edge windows + one post-edge window, equal widths)
                const double wdt = std::min(20.0, (w.bg1 - w.bg0) / 2);
                auto p1 = Eels::windowImage(*hl, w.bg1 - 2 * wdt, w.bg1 - wdt), p2 = Eels::windowImage(*hl, w.bg1 - wdt, w.bg1);
                auto po = Eels::windowImage(*hl, w.sig0, w.sig0 + wdt);
                auto tw = Eels::eftemThreeWindow(*p1, w.bg1 - 1.5 * wdt, *p2, w.bg1 - 0.5 * wdt, *po, w.sig0 + 0.5 * wdt);
                auto jr = Eels::eftemJumpRatio(*po, *p2);
                if (tw) { std::printf("   EFTEM 3-window (from SI slices, %.0f eV wide): %s\n   EFTEM jump ratio: %s\n", wdt, qPrintable(stats(tw->px)), qPrintable(stats(jr->px))); writeF32("eftem3_" + tag + ".f32", tw->px); }
            }
            if (ll) {
                // Fourier-ratio on the Ti L edge: background-subtracted sum spectrum, deconvolved with the low-loss sum
                Eels::Edge edge;
                for (auto& e : Eels::edgesOf(22)) if (e.shell == "L2,3") edge = e;
                const auto w = Eels::defaultWindows(edge, hl->e0, hl->energy(hl->n - 1));
                std::vector<double> bg;
                Eels::edgeSpectrum(sum, hl->e0, hl->de, w, Eels::BgMethod(method), &bg);
                std::vector<double> sub(sum.size(), 0.0);
                const int c0 = hl->channel(w.bg0);
                for (size_t c = size_t(c0); c < sum.size(); ++c) sub[c] = std::isfinite(bg[c]) ? sum[c] - bg[c] : 0;
                t.start();
                const auto fr = Eels::fourierRatio(sub, hl->e0, ll->sum(), ll->e0, hl->de);
                std::printf("Fourier-ratio (Ti L2,3, sum): %lld ms\n", t.elapsed());
                writeCsv("hl_sum_TiL_fratio.csv", hl->axis(), {sub, fr});
                t.start();
                auto frsi = Eels::fourierRatioSI(*hl, *ll);
                std::printf("Fourier-ratio SI (raw core loss): %lld ms\n", t.elapsed());
            }
        }
        for (auto& e : dm->eels)
            if (e->pixels() == 1) {
                const auto s = e->spectrum(0, 0);
                std::printf("spectrum '%s': ZLP %.3f eV, FWHM %.3f eV, t/λ %.4f\n", qPrintable(e->name), Eels::zlpPosition(s.data(), e->n, e->e0, e->de),
                            Eels::zlpFwhm(s.data(), e->n, e->e0, e->de), e->lowLoss ? Eels::logRatioSpectrum(s, e->e0, e->de) : std::nan(""));
                if (!e->lowLoss)
                    for (auto& c : Eels::findEdges(s, e->e0, e->de, qEnvironmentVariable("EELS_SENS", "6").toDouble())) {
                        std::printf("  auto edge %7.1f eV  %5.1fσ  jump %.3f :", c.energy, c.significance, c.jump);
                        for (auto& [ed, sc] : c.matches) std::printf("  %s %.0f (%.2f)", qPrintable(ed.label()), ed.onset, sc);
                        std::printf("\n");
                    }
            }
        return 0;
    }
    if (argc >= 3 && QString(argv[1]) == "--dmtest") {  // Gatan DM3/DM4 reader check (env DM_GREP=regex dumps matching tags)
        QGuiApplication g(argc, argv);
        for (int a = 2; a < argc; ++a) {
            const QString path = QString::fromLocal8Bit(argv[a]);
            QElapsedTimer t; t.start();
            QString err;
            auto dm = GatanDM::open(path, &err);
            std::printf("\n%s  (%lld ms)\n", qPrintable(QFileInfo(path).fileName()), t.elapsed());
            if (!dm) { std::printf("  ERROR: %s\n", qPrintable(err)); continue; }
            for (const auto& im : dm->images) {
                double sum = 0, mn = 1e300, mx = -1e300;
                for (float v : im->px) { sum += v; mn = std::min(mn, double(v)); mx = std::max(mx, double(v)); }
                std::printf("  image '%s' %dx%d  pixel %s%s  min %.4g max %.4g mean %.6g\n", qPrintable(im->title), im->width, im->height,
                            im->scaleX > 0 ? qPrintable(im->reciprocal ? Units::formatReciprocal(im->scaleX) : Units::formatLength(im->scaleX, 4)) : "uncalibrated",
                            im->reciprocal ? " (reciprocal)" : "", mn, mx, sum / im->px.size());
                for (const auto& [k, v] : im->properties) if (!k.startsWith("§")) std::printf("      %s: %s\n", qPrintable(k), qPrintable(v));
            }
            for (const auto& sp : dm->spectra) std::printf("  spectrum '%s' %zu ch, %.4g keV/ch, offset %.5g keV\n", qPrintable(sp->title), sp->counts.size(), sp->dispersion, sp->offset);
            if (qEnvironmentVariableIsSet("DM_GREP") && dm->tags) {  // tag leaves whose path matches (regex, case-insensitive)
                const QRegularExpression rx(qEnvironmentVariable("DM_GREP"), QRegularExpression::CaseInsensitiveOption);
                std::function<void(const nlohmann::json&, const std::string&)> walk = [&](const nlohmann::json& j, const std::string& p) {
                    if (j.is_object()) { for (auto it = j.begin(); it != j.end(); ++it) walk(it.value(), p + "/" + it.key()); }
                    else if (j.is_array()) { if (j.size() <= 8) for (size_t i = 0; i < j.size(); ++i) walk(j[i], p + "[" + std::to_string(i) + "]"); }
                    else if (rx.match(QString::fromStdString(p)).hasMatch()) std::printf("    %s = %s\n", p.c_str(), j.dump().substr(0, 120).c_str());
                };
                walk(*dm->tags, "");
            }
            for (const auto& n : dm->notes) std::printf("  note: %s\n", qPrintable(n));
            QImage th = GatanDM::readThumbnail(path);
            std::printf("  thumbnail: %dx%d\n", th.width(), th.height());
        }
        return 0;
    }
    if (argc == 2 && QString(argv[1]) == "--displaytest") {  // switching the Display panel between maps must not write levels back
        QApplication app(argc, argv);
        auto mk = [](double scale) {
            auto im = std::make_shared<ImageData>();
            im->width = im->height = 64;
            im->px.resize(64 * 64);
            for (size_t i = 0; i < im->px.size(); ++i) im->px[i] = float(scale * (i % 97) / 97.0);
            return im;
        };
        DisplayPanel dp;
        int emitted = 0;
        DisplayParams last;
        QObject::connect(&dp, &DisplayPanel::displayChanged, [&](const DisplayParams& d) { ++emitted; last = d; });
        DisplayParams net; net.vmin = 1234.567; net.vmax = 4321.987;   // a Net-count map
        DisplayParams at; at.vmin = 1.07; at.vmax = 12.3;              // an at% map
        dp.setTarget(mk(5000), net);
        dp.setTarget(mk(100), at);
        std::printf("after switching Net → at%%: %d level change(s) emitted%s\n", emitted, emitted ? QString(" (vmin %1, vmax %2) — BUG").arg(last.vmin).arg(last.vmax).toUtf8().constData() : " — OK");
        dp.setTarget(mk(5000), net);
        std::printf("after switching back: %d emitted %s\n", emitted, emitted ? "— BUG" : "— OK");
        return 0;
    }
    if (argc == 3 && QString(argv[1]) == "--sitest") {  // EDX workspace off-screen: levels when switching Net ↔ at%
        QApplication app(argc, argv);
        QString err;
        auto emd = VeloxEmd::open(QString::fromLocal8Bit(argv[2]), &err);
        if (!emd || !emd->hasSpectrumImage()) { std::printf("no SI\n"); return 1; }
        auto eds = emd->loadEdsStreams();
        QList<ImagePtr> refs;
        auto* tab = new SpectrumImageTab(eds, refs, emd->savedMapElements(), "test");
        auto wait = [&](int ms) { QElapsedTimer t; t.start(); while (t.elapsed() < ms) app.processEvents(QEventLoop::AllEvents, 50); };
        wait(6000);  // maps computed (timers + background work)
        auto group = tab->findChild<QButtonGroup*>();
        auto show = [&](const char* what) {
            const auto d = tab->selectedDisplay();
            auto img = tab->selectedImage();
            std::printf("%-14s %-28s levels %.3g – %.3g\n", what, img ? qPrintable(img->title) : "-", d.vmin, d.vmax);
        };
        show("Counts");
        for (int m : {1, 3, 1, 3, 2}) {
            group->button(m)->click();
            wait(1500);
            show(QStringList{"Counts", "Net", "wt%", "at%"}[m].toLatin1().constData());
        }
        // user adjusts at% levels, goes to Net and back: must come back
        group->button(3)->click();
        wait(500);
        auto d = tab->selectedDisplay();
        d.vmin = 12; d.vmax = 34;
        tab->setSelectedDisplay(d);
        group->button(1)->click();
        wait(500);
        group->button(3)->click();
        wait(500);
        show("at% (restored)");
        // EDX settings preset round trip (files go to $XDG_DATA_HOME when testing)
        QCoreApplication::setApplicationName("OpenTEM");
        QCoreApplication::setOrganizationName("OpenTEM");
        const QJsonObject before = tab->presetSettings();
        QString perr;
        SiPresets::save("test preset", before, &perr);
        group->button(0)->click();
        tab->clearElements();
        wait(500);
        tab->applyPreset(SiPresets::load("test preset"));
        wait(4000);
        const QJsonObject after = tab->presetSettings();
        QStringList a, b;
        for (const auto& v : before["elements"].toArray()) a << v.toObject()["symbol"].toString() + ":" + v.toObject()["line"].toString() + ":" + v.toObject()["color"].toString();
        for (const auto& v : after["elements"].toArray()) b << v.toObject()["symbol"].toString() + ":" + v.toObject()["line"].toString() + ":" + v.toObject()["color"].toString();
        std::printf("preset: %s\n  saved   %s mode %d\n  applied %s mode %d  → %s\n", qPrintable(SiPresets::dir()), qPrintable(a.join(" ")), before["mode"].toInt(),
                    qPrintable(b.join(" ")), after["mode"].toInt(), (a == b && before["mode"] == after["mode"] && before["quant"] == after["quant"]) ? "IDENTICAL" : "DIFFERENT");
        std::printf("  presets on disk: %s\n", qPrintable(SiPresets::names().join(", ")));
        return 0;
    }
    if (argc == 3 && QString(argv[1]) == "--palettetest") {  // raw palette vs. the 6 colours picked for maps on black
        QGuiApplication g(argc, argv);
        QCoreApplication::setApplicationName("OpenTEM");
        QCoreApplication::setOrganizationName("OpenTEM");
        auto all = Palettes::all();
        const QList<Palettes::Palette> sel = all;
        const int rowH = 40, W = 1100;
        QImage img(W, rowH * int(sel.size()) + 10, QImage::Format_RGB32);
        img.fill(QColor(10, 12, 16));
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        QFont f("Roboto Condensed");
        f.setPixelSize(13);
        p.setFont(f);
        for (int i = 0; i < sel.size(); ++i) {
            const int y = 5 + i * rowH;
            p.setPen(QColor(220, 228, 240));
            p.drawText(QRect(8, y, 360, rowH), Qt::AlignVCenter, sel[i].name.left(52));
            for (int k = 0; k < sel[i].colors.size() && k < 10; ++k) p.fillRect(QRect(370 + k * 26, y + 10, 24, 20), sel[i].colors[k]);
            const auto pick = Palettes::pickForMaps(sel[i], 6);
            for (int k = 0; k < pick.size(); ++k) {
                QRadialGradient gr(QPointF(680 + k * 66, y + 20), 22);
                QColor c = pick[k];
                gr.setColorAt(0, c);
                c.setAlpha(0);
                gr.setColorAt(1, c);
                p.setPen(Qt::NoPen);
                p.setBrush(gr);
                p.drawEllipse(QPointF(680 + k * 66, y + 20), 22, 18);
            }
        }
        p.end();
        img.save(QString::fromLocal8Bit(argv[2]));
        std::printf("%lld palettes total, %lld shown\n", (long long)all.size(), (long long)sel.size());
        return 0;
    }
    if (argc == 4 && QString(argv[1]) == "--exportdlgtest") {  // drive the Export dialog off-screen: background export + progress
        QApplication app(argc, argv);
        Theme::apply(app);
        QString err;
        auto emd = VeloxEmd::open(QString::fromLocal8Bit(argv[2]), &err);
        if (!emd) return 1;
        ImagePtr img;
        for (int i = 0; i < int(emd->signalList().size()) && !img; ++i) img = emd->loadImage(i, 0);
        DisplayParams d;
        auto lv = Proc::autoLevels(*img);
        d.vmin = lv.first;
        d.vmax = lv.second;
        Figure::Panel pn;
        pn.image = Render::toQImage(*img, d);
        pn.scaleX = img->scaleX;
        pn.title = img->title;
        ExportSource src;
        src.baseName = "dlgtest";
        src.folder = QString::fromLocal8Bit(argv[3]);
        src.current = {pn, pn};
        src.rawCurrent = {img};
        ExportDialog dlg(src);
        dlg.resize(1200, 860);
        QPushButton* go = nullptr;
        for (auto* b : dlg.findChildren<QPushButton*>()) if (b->text() == "Export") go = b;
        auto* bar = dlg.findChild<QProgressBar*>();
        auto* logw = dlg.findChild<QPlainTextEdit*>();
        auto* sizeInfo = [&]() -> QLabel* { for (auto* l : dlg.findChildren<QLabel*>()) if (l->text().startsWith("Figure:")) return l; return nullptr; }();
        QTimer::singleShot(300, [&] {
            if (sizeInfo) std::printf("size info: %s\n", qPrintable(sizeInfo->text()));
            if (go) go->click();
        });
        QStringList seen;
        QTimer poll;
        QObject::connect(&poll, &QTimer::timeout, [&] {
            if (bar && !seen.contains(bar->format())) { seen << bar->format(); std::printf("progress: %s\n", qPrintable(bar->format())); }
            if (logw && (logw->toPlainText().contains("Done:") || logw->toPlainText().contains("Cancelled"))) {
                std::printf("log:\n%s\n", qPrintable(logw->toPlainText()));
                app.quit();
            }
        });
        poll.start(20);
        QTimer::singleShot(120000, &app, &QApplication::quit);
        return app.exec();
    }
    if (argc == 4 && QString(argv[1]) == "--particleui") {  // particle / grain workspace off-screen (never shown): run, print, export
        // env PT_MODE=bubbles|precip|grains, PT_JSON=settings.json, PT_SET='{"bubbles":{"thr_offset":0.5}}' (merged),
        // PT_ROI=x,y,w,h, PT_NMPX, PT_REPEAT=n (timing), PT_W (annotated PNG width, default 2048)
        QApplication app(argc, argv);
        QApplication::setApplicationName("opentem");
        QApplication::setOrganizationName("OpenTEM-test");
        Theme::apply(app);
        QString err;
        QElapsedTimer tl;
        tl.start();
        ImagePtr img = ParticleTab::loadImageFile(QString::fromLocal8Bit(argv[2]), &err);
        if (!img) { std::printf("open failed: %s\n", qPrintable(err)); return 1; }
        std::printf("loaded %dx%d in %lld ms, %g nm/px\n", img->width, img->height, (long long)tl.elapsed(), img->scaleX * 1e9);
        if (!qEnvironmentVariableIsSet("PT_KEEP")) QSettings("OpenTEM-test", "opentem").remove("particles");  // PT_KEEP: start from saved settings
        ParticleTab t(img);
        t.resize(1600, 1000);
        QJsonObject o;
        if (qEnvironmentVariableIsSet("PT_JSON")) {
            QFile f(qEnvironmentVariable("PT_JSON"));
            if (f.open(QIODevice::ReadOnly)) o = QJsonDocument::fromJson(f.readAll()).object();
        }
        const QString mode = qEnvironmentVariable("PT_MODE", "bubbles");
        o["mode"] = Part::modeNames()[mode.startsWith("g") ? 2 : mode.startsWith("p") ? 1 : 0];
        if (qEnvironmentVariableIsSet("PT_SET")) {
            const QJsonObject extra = QJsonDocument::fromJson(qEnvironmentVariable("PT_SET").toUtf8()).object();
            for (auto it = extra.begin(); it != extra.end(); ++it) {
                if (it.value().isObject()) {
                    QJsonObject sub = o[it.key()].toObject();
                    const QJsonObject e2 = it.value().toObject();
                    for (auto j = e2.begin(); j != e2.end(); ++j) sub[j.key()] = j.value();
                    o[it.key()] = sub;
                } else o[it.key()] = it.value();
            }
        }
        t.setParams(o);
        if (qEnvironmentVariableIsSet("PT_NMPX")) t.setScale(qEnvironmentVariable("PT_NMPX").toDouble());
        if (qEnvironmentVariableIsSet("PT_ROI")) {
            const QStringList v = qEnvironmentVariable("PT_ROI").split(',');
            t.setRegion(QRect(v[0].toInt(), v[1].toInt(), v[2].toInt(), v[3].toInt()));
        }
        const int rep = std::max(1, qEnvironmentVariable("PT_REPEAT", "1").toInt());
        QElapsedTimer tm;
        for (int i = 0; i < rep; ++i) {
            tm.restart();
            t.runNow();
            std::printf("run %d: segment %.0f ms, total incl. measure + results %lld ms, %d objects\n", i + 1, t.lastMs(), (long long)tm.elapsed(), t.objectCount());
        }
        const QString out = QString::fromLocal8Bit(argv[3]);
        QDir().mkpath(out);
        const QString base = out + "/" + QFileInfo(QString::fromLocal8Bit(argv[2])).completeBaseName() + "_" + mode;
        QString e;
        if (!t.exportCsv(base + "_objects.csv", &e)) std::printf("csv: %s\n", qPrintable(e));
        if (!t.exportSummary(base + "_summary.txt", &e)) std::printf("txt: %s\n", qPrintable(e));
        if (!t.exportHistogram(base + "_histogram.png", &e)) std::printf("hist: %s\n", qPrintable(e));
        t.exportHistogram(base + "_histogram.pdf", &e);
        t.renderAnnotated(qEnvironmentVariable("PT_W", "2048").toInt()).save(base + "_annotated.png");
        t.grab().save(base + "_ui.png");
        std::printf("%s\n", qPrintable(t.summaryText().section("\nParameters:", 0, 0)));
        return 0;
    }
    if (argc == 3 && QString(argv[1]) == "--saedui") {  // construct the SAED workspace off-screen (smoke test)
        QApplication app(argc, argv);
        QApplication::setApplicationName("OpenTEM");
        QApplication::setOrganizationName("OpenTEM");
        Theme::apply(app);
        QString err;
        ImagePtr img;
        std::unique_ptr<VeloxEmd> emd;
        if (GatanDM::isDmFile(QString::fromLocal8Bit(argv[2]))) {
            auto dm = GatanDM::open(QString::fromLocal8Bit(argv[2]), &err);
            if (!dm || dm->images.isEmpty()) { std::printf("open failed: %s\n", qPrintable(err)); return 1; }
            img = dm->images.first();
        } else {
            emd = VeloxEmd::open(QString::fromLocal8Bit(argv[2]), &err);
            if (!emd) { std::printf("open failed\n"); return 1; }
            for (int i = 0; i < int(emd->signalList().size()) && !img; ++i) img = emd->loadImage(i, 0);
        }
        auto* t = new SaedTab(img);
        t->resize(1400, 900);
        if (qEnvironmentVariableIsSet("SAED_CIF")) {
            QString e;
            if (!t->loadCifFile(qEnvironmentVariable("SAED_CIF"), &e)) std::printf("cif: %s\n", qPrintable(e));
            if (qEnvironmentVariableIsSet("SAED_SB")) ImageView::s_scaleCorner = qEnvironmentVariable("SAED_SB").toInt();
            if (qEnvironmentVariableIsSet("SAED_SBTEXT")) ImageView::s_scaleText = qEnvironmentVariable("SAED_SBTEXT").toDouble();
            if (qEnvironmentVariableIsSet("SAED_CORR")) t->setCorrection(qEnvironmentVariable("SAED_CORR").toDouble());
            if (qEnvironmentVariableIsSet("SAED_LABEL")) t->setLabelSize(qEnvironmentVariable("SAED_LABEL").toInt());
            if (qEnvironmentVariableIsSet("SAED_CROP")) {  // "x,y,w,h": crop inside the SAED tab first
                const QStringList v = qEnvironmentVariable("SAED_CROP").split(',');
                t->view()->setRoi(QRectF(v[0].toDouble(), v[1].toDouble(), v[2].toDouble(), v[3].toDouble()));
                t->cropToSelection();
            }
            if (qEnvironmentVariableIsSet("SAED_RINGS")) t->detectAndIndexRings();
            else t->autoIndex(qEnvironmentVariableIsSet("SAED_FREE"));
            if (qEnvironmentVariableIsSet("SAED_LMODE")) t->setLabelMode(qEnvironmentVariable("SAED_LMODE").toInt());
            if (qEnvironmentVariableIsSet("SAED_INFO")) t->setInfoSize(qEnvironmentVariable("SAED_INFO").toInt());
            if (qEnvironmentVariableIsSet("SAED_PNG")) t->renderLabelled(qEnvironmentVariableIsSet("SAED_W") ? qEnvironmentVariable("SAED_W").toInt() : 1400).save(qEnvironmentVariable("SAED_PNG"));
            if (qEnvironmentVariableIsSet("SAED_TIPPNG")) {  // render the rms hover help as the tooltip would show it
                QLabel l;
                l.setTextFormat(Qt::RichText);
                l.setWordWrap(true);
                l.setFixedWidth(560);
                l.setStyleSheet(Theme::css("background:#222c39; color:#d8e0ec; border:1px solid #3a4a5e; padding:6px;"));
                for (auto* tw : t->findChildren<QTableWidget*>())
                    if (tw->columnCount() == 5 && tw->horizontalHeaderItem(3) && tw->horizontalHeaderItem(3)->text().startsWith("rms")) l.setText(tw->horizontalHeaderItem(3)->toolTip());
                l.adjustSize();
                l.grab().save(qEnvironmentVariable("SAED_TIPPNG"));
            }
            if (qEnvironmentVariableIsSet("SAED_UIPNG")) {  // whole workspace, for a visual check of the controls
                t->resize(1500, 1100);
                t->grab().save(qEnvironmentVariable("SAED_UIPNG"));
            }
        }
        if (qEnvironmentVariableIsSet("SAED_PLOT")) {  // radial profile as an exported figure (light + dark)
            auto prof = Saed::radialProfile(*img, Saed::findCentre(*img), 0.5);
            std::vector<double> y, x;
            for (auto& q : prof) if (q.first > 200) { x.push_back(q.first * Saed::pixelSizeInvA(*img) * 10); y.push_back(q.second); }
            XYPlot pl;
            pl.resize(900, 360);
            pl.setFilled(false);
            pl.setLogY(true);
            pl.setLabels("g (nm⁻¹)", "Mean intensity");
            pl.setData(x, y);
            pl.setMarkers({{4.27, "111", QColor(255, 204, 51), 1.0}, {4.94, "200", QColor(255, 204, 51), 0.7}});
            QString e;
            const QString base = qEnvironmentVariable("SAED_PLOT");
            for (QString ext : {"png", "pdf", "svg"}) if (!pl.exportImage(base + "_light." + ext, true, 3.0, &e)) std::printf("plot %s: %s\n", qPrintable(ext), qPrintable(e));
            pl.exportImage(base + "_dark.png", false, 2.0, &e);
        }
        auto pl = t->properties();
        for (auto& p : pl) if (p.first.startsWith("C") || p.first == "Size" || p.first == "Zone axis" || p.first.startsWith("Matched") || p.first.startsWith("rms")) std::printf("%s: %s\n", qPrintable(p.first), qPrintable(p.second));
        delete t;
        std::printf("SaedTab OK\n");
        return 0;
    }
    if (argc >= 3 && QString(argv[1]) == "--saedtest") {
        QCoreApplication core(argc, argv);
        return saedTest(core.arguments().mid(2));
    }
    if (argc == 3 && QString(argv[1]) == "--selftest") {
        QCoreApplication core(argc, argv);
        return selfTest(QString::fromLocal8Bit(argv[2]));
    }
    QApplication app(argc, argv);
    QApplication::setApplicationName("OpenTEM");
    QApplication::setOrganizationName("OpenTEM");
    QApplication::setApplicationVersion(BV_VERSION);
    QApplication::setDesktopFileName("opentem");
    QApplication::setWindowIcon(QIcon(":/icon.png"));

    // One window: files opened from the file manager pile up in the running OpenTEM.
    // `--new-window` (or OPENTEM_NEW_WINDOW=1) starts a separate one.
    QStringList args = app.arguments().mid(1);
    const bool newWindow = args.removeAll("--new-window") > 0 || qEnvironmentVariableIsSet("OPENTEM_NEW_WINDOW");
    QStringList files;
    for (const QString& a : args)
        if (QFileInfo::exists(a)) files << QFileInfo(a).absoluteFilePath();
    QLocalServer* single = nullptr;
    if (!newWindow) {
        if (SingleInstance::sendToRunning(files)) return 0;  // fast path: a window is already there
        // Election: launches started at the same moment (several files double-clicked) take turns, so exactly
        // one becomes the window and the others hand their files to it. QLockFile clears locks of dead processes.
        QLockFile lock(QDir::temp().filePath(SingleInstance::name() + ".lock"));
        lock.setStaleLockTime(0);
        const bool locked = lock.tryLock(10000);
        if (SingleInstance::sendToRunning(files)) return 0;  // the winner is listening now
        single = SingleInstance::listen(&app);
        if (locked) lock.unlock();
    }

    Theme::apply(app);
    Proc::init();

    MainWindow w;
    FileOpenFilter fileOpen(&w);
    app.installEventFilter(&fileOpen);
    if (single && single->isListening()) SingleInstance::accept(single, &w);
    if (QGuiApplication::platformName() != "offscreen") w.show();  // offscreen: single-window tests (GL needs a screen)
    // Start clean; only open what was passed (e.g. double-clicked .emd file).
    for (const QString& f : files) w.openPath(f);
    return app.exec();
}
