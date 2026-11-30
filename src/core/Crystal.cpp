#include "Crystal.h"
#include "Xray.h"
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <complex>
#include <map>
#include <numeric>
#include <tuple>

namespace Cryst {

double dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(const V3& a, const V3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double norm(const V3& a) { return std::sqrt(dot(a, a)); }

// ================================================================ CIF tokenizer
namespace {

struct Tok {
    QString s;
    bool quoted = false;
};

std::vector<Tok> tokenize(const QString& text) {
    std::vector<Tok> out;
    const QStringList lines = text.split('\n');
    for (int li = 0; li < lines.size(); ++li) {
        QString line = lines[li];
        if (line.endsWith('\r')) line.chop(1);
        if (line.startsWith(';')) {  // semicolon text field
            QString v = line.mid(1);
            while (++li < lines.size() && !lines[li].startsWith(';')) v += '\n' + lines[li];
            out.push_back({v.trimmed(), true});
            continue;
        }
        int i = 0;
        const int n = line.size();
        while (i < n) {
            while (i < n && line[i].isSpace()) ++i;
            if (i >= n) break;
            QChar ch = line[i];
            if (ch == '#') break;
            if (ch == '\'' || ch == '"') {
                // closes at the same quote followed by whitespace or end of line
                int j = i + 1;
                while (j < n && !(line[j] == ch && (j + 1 >= n || line[j + 1].isSpace()))) ++j;
                out.push_back({line.mid(i + 1, j - i - 1), true});
                i = j + 1;
                continue;
            }
            int j = i;
            while (j < n && !line[j].isSpace()) ++j;
            out.push_back({line.mid(i, j - i), false});
            i = j;
        }
    }
    return out;
}

struct Loop {
    QStringList tags;
    std::vector<QStringList> rows;
    int col(const QString& t) const { return tags.indexOf(t); }
};

struct Block {
    QMap<QString, QString> items;
    std::vector<Loop> loops;
    QString value(std::initializer_list<const char*> names) const {
        for (const char* n : names)
            if (items.contains(n)) return items.value(n);
        return {};
    }
    const Loop* loopWith(std::initializer_list<const char*> names, QString* found = nullptr) const {
        for (const Loop& l : loops)
            for (const char* n : names)
                if (l.tags.contains(n)) {
                    if (found) *found = n;
                    return &l;
                }
        return nullptr;
    }
};

bool isReserved(const Tok& t) {
    if (t.quoted) return false;
    return t.s.startsWith('_') || t.s.compare("loop_", Qt::CaseInsensitive) == 0 || t.s.startsWith("data_", Qt::CaseInsensitive) ||
           t.s.startsWith("save_", Qt::CaseInsensitive);
}

// First data block only (one structure per file).
Block parseBlock(const std::vector<Tok>& toks, QString* blockName) {
    Block b;
    size_t i = 0;
    while (i < toks.size() && !(!toks[i].quoted && toks[i].s.startsWith("data_", Qt::CaseInsensitive))) ++i;
    if (i < toks.size()) {
        if (blockName) *blockName = toks[i].s.mid(5);
        ++i;
    } else {
        i = 0;  // no data_ header: be lenient
    }
    while (i < toks.size()) {
        const Tok& t = toks[i];
        if (!t.quoted && t.s.startsWith("data_", Qt::CaseInsensitive)) break;  // next structure
        if (!t.quoted && t.s.compare("loop_", Qt::CaseInsensitive) == 0) {
            Loop L;
            ++i;
            while (i < toks.size() && !toks[i].quoted && toks[i].s.startsWith('_')) L.tags << toks[i++].s.toLower();
            QStringList row;
            while (i < toks.size() && !isReserved(toks[i])) {
                row << toks[i++].s;
                if (row.size() == L.tags.size()) {
                    L.rows.push_back(row);
                    row.clear();
                }
            }
            if (!L.tags.isEmpty()) b.loops.push_back(std::move(L));
            continue;
        }
        if (!t.quoted && t.s.startsWith('_')) {
            QString tag = t.s.toLower();
            ++i;
            if (i < toks.size() && !isReserved(toks[i])) b.items.insert(tag, toks[i++].s);
            continue;
        }
        ++i;  // stray value
    }
    return b;
}

// "5.4310(2)" → 5.431; "?" / "." → NaN
double num(const QString& s0) {
    QString s = s0.trimmed();
    int p = s.indexOf('(');
    if (p >= 0) s.truncate(p);
    if (s.isEmpty() || s == "?" || s == ".") return std::nan("");
    bool ok = false;
    double v = s.toDouble(&ok);
    return ok ? v : std::nan("");
}

// "-x+1/2", "x-y", "1/2+z", "+y", "-0.25+x"
bool parseComponent(QString s, double R[3], double& t) {
    s.remove(' ');
    s = s.toLower();
    R[0] = R[1] = R[2] = 0;
    t = 0;
    int i = 0;
    const int n = s.size();
    if (n == 0) return false;
    while (i < n) {
        double sign = 1;
        while (i < n && (s[i] == '+' || s[i] == '-')) {
            if (s[i] == '-') sign = -sign;
            ++i;
        }
        // number (optionally a fraction)
        double val = std::nan("");
        int j = i;
        while (j < n && (s[j].isDigit() || s[j] == '.')) ++j;
        if (j > i) {
            val = s.mid(i, j - i).toDouble();
            i = j;
            if (i < n && s[i] == '/') {
                ++i;
                int k = i;
                while (k < n && (s[k].isDigit() || s[k] == '.')) ++k;
                double den = s.mid(i, k - i).toDouble();
                if (den == 0) return false;
                val /= den;
                i = k;
            }
            if (i < n && s[i] == '*') ++i;
        }
        if (i < n && (s[i] == 'x' || s[i] == 'y' || s[i] == 'z')) {
            int ax = s[i].unicode() - 'x';
            R[ax] += sign * (std::isnan(val) ? 1.0 : val);
            ++i;
        } else if (!std::isnan(val)) {
            t += sign * val;
        } else {
            return false;
        }
    }
    return true;
}

bool parseSymOp(const QString& s, SymOp& op) {
    QStringList parts = s.split(',');
    if (parts.size() != 3) return false;
    for (int r = 0; r < 3; ++r)
        if (!parseComponent(parts[r], op.R[r], op.t[r])) return false;
    return true;
}

QString elementOf(const QString& typeSymbol) {
    // "Fe3+", "O2-", "AL1", "Ow", "Ca2" → element symbol (case-insensitive, 2 letters before 1)
    static const QRegularExpression re("^([A-Za-z]{1,2})");
    auto m = re.match(typeSymbol.trimmed());
    if (!m.hasMatch()) return {};
    QString e = m.captured(1).toLower();
    e[0] = e[0].toUpper();
    if (e.size() == 2 && Xray::zOf(e) == 0) e.truncate(1);
    if (e == "D" || e == "T") e = "H";
    return Xray::zOf(e) > 0 ? e : QString();
}

}  // namespace

// ================================================================ CIF → Crystal
std::optional<Crystal> parseCif(const QString& text, QString* err) {
    QString blockName;
    Block b = parseBlock(tokenize(text), &blockName);
    Crystal c;
    c.a = num(b.value({"_cell_length_a"}));
    c.b = num(b.value({"_cell_length_b"}));
    c.c = num(b.value({"_cell_length_c"}));
    c.alpha = num(b.value({"_cell_angle_alpha"}));
    c.beta = num(b.value({"_cell_angle_beta"}));
    c.gamma = num(b.value({"_cell_angle_gamma"}));
    if (std::isnan(c.alpha)) c.alpha = 90;
    if (std::isnan(c.beta)) c.beta = 90;
    if (std::isnan(c.gamma)) c.gamma = 90;
    if (!(c.a > 0 && c.b > 0 && c.c > 0)) {
        if (err) *err = "No unit cell (_cell_length_a/b/c) found in the CIF.";
        return std::nullopt;
    }
    // reject nonsense before it reaches the geometry (an infinite or huge cell overflowed the reflection range)
    auto okLen = [](double x) { return std::isfinite(x) && x <= 1000; };
    auto okAng = [](double x) { return std::isfinite(x) && x > 0 && x < 180; };
    if (!okLen(c.a) || !okLen(c.b) || !okLen(c.c) || !okAng(c.alpha) || !okAng(c.beta) || !okAng(c.gamma)) {
        if (err) *err = "Unit cell out of range (lengths must be 0–1000 Å, angles 0–180°).";
        return std::nullopt;
    }
    c.spaceGroup = b.value({"_symmetry_space_group_name_h-m", "_space_group_name_h-m_alt", "_space_group.name_h-m_alt"}).simplified();
    c.formula = b.value({"_chemical_formula_sum", "_chemical_formula_structural"}).simplified();
    c.name = b.value({"_chemical_name_mineral", "_chemical_name_common", "_chemical_name_systematic"}).simplified();
    if (c.name.isEmpty() || c.name == "?") c.name = c.formula.isEmpty() ? blockName : c.formula;

    // symmetry operators
    QString opTag;
    if (const Loop* L = b.loopWith({"_symmetry_equiv_pos_as_xyz", "_space_group_symop_operation_xyz", "_space_group_symop.operation_xyz"}, &opTag)) {
        int col = L->col(opTag);
        for (const auto& row : L->rows) {
            SymOp op;
            if (parseSymOp(row[col], op)) c.ops.push_back(op);
            else c.warnings << "Could not parse symmetry operator '" + row[col] + "'";
        }
    } else if (b.items.contains("_symmetry_equiv_pos_as_xyz")) {
        SymOp op;
        if (parseSymOp(b.items.value("_symmetry_equiv_pos_as_xyz"), op)) c.ops.push_back(op);
    }
    if (c.ops.empty()) {
        c.ops.push_back(SymOp{});
        c.warnings << "No symmetry operators in the CIF: only the listed atoms are used (P1). Intensities/absences may be wrong.";
    }

    // atoms
    const Loop* A = b.loopWith({"_atom_site_fract_x"});
    if (!A) {
        if (err) *err = "No atom positions (_atom_site_fract_x) found in the CIF.";
        return std::nullopt;
    }
    const int cx = A->col("_atom_site_fract_x"), cy = A->col("_atom_site_fract_y"), cz = A->col("_atom_site_fract_z");
    const int cl = A->col("_atom_site_label"), ct = A->col("_atom_site_type_symbol"), co = A->col("_atom_site_occupancy");
    const int cu = A->col("_atom_site_u_iso_or_equiv"), cb = A->col("_atom_site_b_iso_or_equiv");
    if (cy < 0 || cz < 0) {
        if (err) *err = "Incomplete atom positions in the CIF.";
        return std::nullopt;
    }
    for (const auto& row : A->rows) {
        Site s;
        s.label = cl >= 0 ? row[cl] : QString();
        s.element = elementOf(ct >= 0 ? row[ct] : s.label);
        s.Z = Xray::zOf(s.element);
        s.x = num(row[cx]);
        s.y = num(row[cy]);
        s.z = num(row[cz]);
        if (std::isnan(s.x) || std::isnan(s.y) || std::isnan(s.z)) continue;
        if (s.Z <= 0) {
            c.warnings << "Unknown element for site '" + s.label + "' — skipped";
            continue;
        }
        double o = co >= 0 ? num(row[co]) : 1.0;
        s.occ = std::isnan(o) ? 1.0 : o;
        double u = cu >= 0 ? num(row[cu]) : std::nan("");
        double bb = cb >= 0 ? num(row[cb]) : std::nan("");
        if (!std::isnan(u) && u > 0) s.B = 8 * M_PI * M_PI * u;
        else if (!std::isnan(bb) && bb > 0) s.B = bb;
        c.asym.push_back(s);
    }
    if (c.asym.empty()) {
        if (err) *err = "No usable atoms in the CIF.";
        return std::nullopt;
    }
    if (!c.finalize(err)) return std::nullopt;
    return c;
}

std::optional<Crystal> loadCif(const QString& path, QString* err) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (err) *err = f.errorString();
        return std::nullopt;
    }
    auto c = parseCif(QString::fromUtf8(f.readAll()), err);
    if (c) c->source = QFileInfo(path).fileName();
    return c;
}

bool Crystal::finalize(QString* err) {
    const double d2r = M_PI / 180;
    const double ca = std::cos(alpha * d2r), cb = std::cos(beta * d2r), cg = std::cos(gamma * d2r), sg = std::sin(gamma * d2r);
    A[0] = {a, 0, 0};
    A[1] = {b * cg, b * sg, 0};
    const double cx = c * cb, cy = c * (ca - cb * cg) / sg, cz2 = c * c - cx * cx - cy * cy;
    if (cz2 <= 0 || sg <= 0) {
        if (err) *err = "Impossible cell angles.";
        return false;
    }
    A[2] = {cx, cy, std::sqrt(cz2)};
    volume = dot(A[0], cross(A[1], A[2]));
    Bs[0] = cross(A[1], A[2]) * (1 / volume);
    Bs[1] = cross(A[2], A[0]) * (1 / volume);
    Bs[2] = cross(A[0], A[1]) * (1 / volume);
    // expand to the full cell
    cell.clear();
    for (const Site& s : asym) {
        const size_t first = cell.size();
        for (const SymOp& op : ops) {
            double p[3];
            const double f[3] = {s.x, s.y, s.z};
            for (int r = 0; r < 3; ++r) {
                p[r] = op.R[r][0] * f[0] + op.R[r][1] * f[1] + op.R[r][2] * f[2] + op.t[r];
                p[r] -= std::floor(p[r]);
                if (p[r] > 1 - 1e-6) p[r] = 0;
            }
            bool dup = false;
            for (size_t k = first; k < cell.size() && !dup; ++k) {
                double dmax = 0;
                const double q[3] = {cell[k].x, cell[k].y, cell[k].z};
                for (int r = 0; r < 3; ++r) {
                    double d = p[r] - q[r];
                    d -= std::round(d);
                    dmax = std::max(dmax, std::fabs(d));
                }
                dup = dmax < 2e-3;
            }
            if (dup) continue;
            Site t = s;
            t.x = p[0];
            t.y = p[1];
            t.z = p[2];
            cell.push_back(t);
        }
    }
    return true;
}

QString Crystal::summary() const {
    auto f = [](double v) { return QString::number(v, 'f', v < 10 ? 4 : 3); };
    QString cellStr;
    const bool cubicLike = std::fabs(a - b) < 1e-4 && std::fabs(a - c) < 1e-4;
    if (cubicLike) cellStr = "a=" + f(a) + " Å";
    else cellStr = QString("a=%1 b=%2 c=%3 Å").arg(f(a), f(b), f(c));
    if (std::fabs(alpha - 90) > 1e-3 || std::fabs(beta - 90) > 1e-3 || std::fabs(gamma - 90) > 1e-3)
        cellStr += QString(" α=%1 β=%2 γ=%3°").arg(alpha, 0, 'f', 2).arg(beta, 0, 'f', 2).arg(gamma, 0, 'f', 2);
    QString sg = spaceGroup.isEmpty() ? QString() : "  " + QString(spaceGroup).remove(' ');
    return name + sg + "  " + cellStr;
}

// ================================================================ scattering
double scatteringFactor(int Z, double s) {
    // Born amplitude of a Yukawa-screened Coulomb potential (Lenz–Wentzel):
    //   f(q) = 2Z / a0 / (q² + 1/R²),   q = 4πs,   R = 0.885 a0 Z^(-1/3)
    constexpr double a0 = 0.529177;  // Å
    const double R = 0.885 * a0 / std::cbrt(double(std::max(1, Z)));
    const double q = 4 * M_PI * s;
    return 2.0 * Z / a0 / (q * q + 1.0 / (R * R));
}

std::vector<Reflection> reflections(const Crystal& c, double gmax) {
    std::vector<Reflection> out;
    auto lim = [gmax](double len) {  // clamp as double first: never convert an out-of-range value to int
        const double v = std::floor(gmax * len) + 1;
        return std::isfinite(v) ? int(std::clamp(v, 0.0, 40.0)) : 0;
    };
    const int hm = lim(c.a), km = lim(c.b), lm = lim(c.c);
    struct Atom {
        double x, y, z, occ, B;
        int Z;
    };
    std::vector<Atom> atoms;
    for (const Site& s : c.cell) atoms.push_back({s.x, s.y, s.z, s.occ, s.B, s.Z});
    std::vector<std::vector<Reflection>> perH(size_t(2 * hm + 1));
#pragma omp parallel for schedule(dynamic)
    for (int hi = 0; hi < 2 * hm + 1; ++hi) {
        const int h = hi - hm;
        auto& bucket = perH[size_t(hi)];
        for (int k = -km; k <= km; ++k)
            for (int l = -lm; l <= lm; ++l) {
                if (h == 0 && k == 0 && l == 0) continue;
                V3 g = c.gvec(h, k, l);
                double gl = norm(g);
                if (gl > gmax) continue;
                const double s = gl / 2, s2 = s * s;
                std::complex<double> F = 0;
                for (const Atom& a : atoms) {
                    double f = scatteringFactor(a.Z, s) * a.occ * std::exp(-a.B * s2);
                    double ph = 2 * M_PI * (h * a.x + k * a.y + l * a.z);
                    F += f * std::complex<double>(std::cos(ph), std::sin(ph));
                }
                bucket.push_back({h, k, l, gl, std::norm(F), g});
            }
    }
    for (auto& b : perH) out.insert(out.end(), b.begin(), b.end());
    double Imax = 0;
    for (auto& r : out) Imax = std::max(Imax, r.I);
    if (Imax <= 0) return {};
    std::vector<Reflection> kept;
    kept.reserve(out.size());
    for (auto& r : out) {
        r.I /= Imax;
        if (r.I > 1e-6) kept.push_back(r);  // below this: systematically absent
    }
    std::sort(kept.begin(), kept.end(), [](const Reflection& a, const Reflection& b) { return a.g < b.g; });
    return kept;
}

QString hklString(int h, int k, int l, bool brackets) {
    if (brackets) return QString("(%1 %2 %3)").arg(h).arg(k).arg(l);
    auto one = [](int v) {
        // overbar notation for negative indices, e.g. 1̄
        QString s = QString::number(std::abs(v));
        if (v < 0) {
            QString o;
            for (QChar ch : s) { o += ch; o += QChar(0x0305); }
            return o;
        }
        return s;
    };
    const bool big = std::abs(h) > 9 || std::abs(k) > 9 || std::abs(l) > 9;
    return big ? QString("%1 %2 %3").arg(one(h), one(k), one(l)) : one(h) + one(k) + one(l);
}

QString uvwString(int u, int v, int w) { return QString("[%1 %2 %3]").arg(u).arg(v).arg(w); }

std::vector<Family> families(const std::vector<Reflection>& refl) {
    std::vector<Family> out;
    // refl is sorted by g
    size_t i = 0;
    while (i < refl.size()) {
        size_t j = i;
        while (j < refl.size() && std::fabs(refl[j].g - refl[i].g) <= 1e-5 * refl[i].g) ++j;
        Family f;
        f.g = refl[i].g;
        f.mult = int(j - i);
        // distinct forms inside the ring (same d, different |F|) e.g. 333 / 511
        std::vector<std::pair<double, std::array<int, 3>>> forms;
        auto better = [](const std::array<int, 3>& a, const std::array<int, 3>& b) {
            auto nonneg = [](const std::array<int, 3>& v) { return (v[0] >= 0) + (v[1] >= 0) + (v[2] >= 0); };
            if (nonneg(a) != nonneg(b)) return nonneg(a) > nonneg(b);
            return a > b;
        };
        for (size_t k = i; k < j; ++k) {
            f.I += refl[k].I;
            std::array<int, 3> hkl{refl[k].h, refl[k].k, refl[k].l};
            bool placed = false;
            for (auto& fm : forms)
                if (std::fabs(fm.first - refl[k].I) <= 1e-3 * std::max(fm.first, refl[k].I)) {
                    if (better(hkl, fm.second)) fm.second = hkl;
                    placed = true;
                    break;
                }
            if (!placed) forms.push_back({refl[k].I, hkl});
        }
        std::sort(forms.begin(), forms.end(), [](auto& a, auto& b) { return a.first > b.first; });
        QStringList labels;
        for (auto& fm : forms) labels << hklString(fm.second[0], fm.second[1], fm.second[2]);
        f.h = forms[0].second[0];
        f.k = forms[0].second[1];
        f.l = forms[0].second[2];
        f.label = labels.join("/");
        out.push_back(f);
        i = j;
    }
    double Imax = 0;
    for (auto& f : out) Imax = std::max(Imax, f.I);
    for (auto& f : out) f.I = Imax > 0 ? f.I / Imax : 0;
    return out;
}

// ================================================================ rings
RingSolution indexRings(const std::vector<Family>& fam, const std::vector<double>& gMeas, double tolPct, double scaleTolPct) {
    RingSolution best;
    best.matched = -1;
    if (fam.empty() || gMeas.empty()) return best;
    // Try calibration scales suggested by pairing each of the first rings with each family,
    // keep the scale that matches the most rings with the smallest error.
    std::vector<double> trial{1.0};
    for (size_t r = 0; r < std::min<size_t>(gMeas.size(), 4); ++r)
        for (const Family& f : fam) {
            double s = gMeas[r] / f.g;
            if (std::fabs(s - 1) * 100 <= scaleTolPct) trial.push_back(s);
        }
    for (double s0 : trial) {
        RingSolution sol;
        sol.scale = s0;
        for (int iter = 0; iter < 2; ++iter) {
            sol.matches.clear();
            sol.matched = 0;
            double se = 0, num = 0, den = 0;
            for (size_t r = 0; r < gMeas.size(); ++r) {
                RingMatch m;
                m.ring = int(r);
                m.gMeas = gMeas[r];
                double bestErr = 1e9;
                for (size_t k = 0; k < fam.size(); ++k) {
                    double e = (gMeas[r] / sol.scale - fam[k].g) / fam[k].g * 100;
                    if (std::fabs(e) < std::fabs(bestErr)) {
                        bestErr = e;
                        m.family = int(k);
                    }
                }
                if (m.family >= 0 && std::fabs(bestErr) <= tolPct) {
                    m.gCalc = fam[size_t(m.family)].g;
                    m.errPct = bestErr;
                    ++sol.matched;
                    se += bestErr * bestErr;
                    num += gMeas[r] * m.gCalc;
                    den += m.gCalc * m.gCalc;
                } else {
                    m.family = -1;
                }
                sol.matches.push_back(m);
            }
            sol.rmsPct = sol.matched ? std::sqrt(se / sol.matched) : 0;
            if (den > 0) {
                double s = num / den;  // least-squares calibration
                if (std::fabs(s - 1) * 100 <= scaleTolPct) sol.scale = s;
            }
        }
        if (sol.matched > best.matched || (sol.matched == best.matched && sol.rmsPct < best.rmsPct)) best = sol;
    }
    return best;
}

// ================================================================ unknown / multiphase
std::vector<double> latticeRingG(double a, double b, double c, double alpha, double beta, double gamma, const QString& spaceGroup, double gmax) {
    Crystal x;
    x.a = a; x.b = b; x.c = c;
    x.alpha = alpha; x.beta = beta; x.gamma = gamma;
    if (!x.finalize(nullptr)) return {};
    QChar L = 'P';
    for (QChar ch : spaceGroup) if (ch.isLetter()) { L = ch.toUpper(); break; }
    const bool hexAxes = std::fabs(gamma - 120) < 0.5;
    auto allowed = [&](int h, int k, int l) {
        switch (L.unicode()) {
        case 'I': return (h + k + l) % 2 == 0;
        case 'F': return ((h & 1) == (k & 1)) && ((k & 1) == (l & 1));
        case 'C': return (h + k) % 2 == 0;
        case 'A': return (k + l) % 2 == 0;
        case 'B': return (h + l) % 2 == 0;
        case 'R': return !hexAxes || ((-h + k + l) % 3 + 3) % 3 == 0;
        default: return true;
        }
    };
    const int hm = std::min(30, int(gmax * a) + 1), km = std::min(30, int(gmax * b) + 1), lm = std::min(30, int(gmax * c) + 1);
    std::vector<double> g;
    for (int h = -hm; h <= hm; ++h)
        for (int k = -km; k <= km; ++k)
            for (int l = -lm; l <= lm; ++l) {
                if (!h && !k && !l) continue;
                if (!allowed(h, k, l)) continue;
                const double v = norm(x.gvec(h, k, l));
                if (v <= gmax) g.push_back(v);
            }
    std::sort(g.begin(), g.end());
    std::vector<double> u;
    for (double v : g) if (u.empty() || v - u.back() > 1e-5 * v) u.push_back(v);
    return u;
}

ScreenScore screenRings(const std::vector<double>& calcG, const std::vector<double>& gMeas, double tolPct, double scaleTolPct) {
    ScreenScore best;
    if (calcG.empty() || gMeas.empty()) return best;
    const double tol = tolPct / 100;
    std::vector<double> trial{1.0};
    for (size_t r = 0; r < std::min<size_t>(gMeas.size(), 3); ++r)
        for (double g : calcG) {
            if (g > 2 * gMeas.back()) break;
            const double s = gMeas[r] / g;
            if (std::fabs(s - 1) * 100 <= scaleTolPct) trial.push_back(s);
        }
    for (double s : trial) {
        ScreenScore sc;
        sc.scale = s;
        double se = 0;
        for (size_t r = 0; r < gMeas.size(); ++r) {
            const double g = gMeas[r] / s;
            auto it = std::lower_bound(calcG.begin(), calcG.end(), g);
            double bestE = 1e9;
            for (auto j : {it, it == calcG.begin() ? it : it - 1})
                if (j != calcG.end()) bestE = std::min(bestE, std::fabs(*j - g) / g);
            if (bestE > tol) continue;
            // chance probability: calculated rings within ±5 % of g, each covering a 2·tol window
            const auto lo = std::lower_bound(calcG.begin(), calcG.end(), g * 0.95), hi = std::upper_bound(calcG.begin(), calcG.end(), g * 1.05);
            const double p = std::min(1.0, double(hi - lo) * 2 * tol / 0.10);
            sc.score += 1 - p;
            ++sc.matched;
            sc.rings.push_back(int(r));
            se += bestE * bestE * 1e4;
        }
        sc.rmsPct = sc.matched ? std::sqrt(se / sc.matched) : 0;
        if (sc.score > best.score + 1e-9 || (std::fabs(sc.score - best.score) < 1e-9 && sc.rmsPct < best.rmsPct)) best = sc;
    }
    return best;
}

double intensityCoverage(const std::vector<Family>& fam, const RingSolution& s, double gLo, double gHi) {
    double tot = 0, got = 0;
    std::vector<char> hit(fam.size(), 0);
    for (const auto& m : s.matches)
        if (m.family >= 0) hit[size_t(m.family)] = 1;
    for (size_t i = 0; i < fam.size(); ++i) {
        const double g = fam[i].g * s.scale;
        if (g < gLo || g > gHi) continue;
        tot += fam[i].I;
        if (hit[i]) got += fam[i].I;
    }
    return tot > 0 ? got / tot : 0;
}

namespace {
// Greedy multi-phase assignment at a fixed calibration scale.
MultiRingResult greedyAtScale(const std::vector<const std::vector<Family>*>& fams, const std::vector<double>& gMeas, double tolPct, double scale,
                              int maxPhases, double* quality) {
    MultiRingResult res;
    res.scale = scale;
    const int n = int(gMeas.size()), P = int(fams.size());
    const double gLo = gMeas.front() * (1 - tolPct / 100), gHi = gMeas.back() * (1 + tolPct / 100);
    std::vector<double> g0(gMeas);
    for (double& g : g0) g /= scale;
    std::vector<RingSolution> sol(static_cast<size_t>(P));
    std::vector<double> cov(static_cast<size_t>(P), 0.0);
    for (int p = 0; p < P; ++p) {
        sol[size_t(p)] = indexRings(*fams[size_t(p)], g0, tolPct, 0.0);
        sol[size_t(p)].scale *= scale;
        sol[size_t(p)].phase = p;
        for (auto& m : sol[size_t(p)].matches) m.gMeas = gMeas[size_t(m.ring)];
        cov[size_t(p)] = intensityCoverage(*fams[size_t(p)], sol[size_t(p)], gLo, gHi);
    }
    std::vector<char> explained(static_cast<size_t>(n), 0), used(static_cast<size_t>(P), 0);
    // evidence of one match: not likely by chance (dense calculated rings), and to a ring the phase
    // actually makes strong (a coincidence with a very weak reflection proves little)
    std::vector<double> imax(static_cast<size_t>(P), 0.0);
    for (int p = 0; p < P; ++p)
        for (const auto& x : *fams[size_t(p)])
            if (x.g * scale >= gLo && x.g * scale <= gHi) imax[size_t(p)] = std::max(imax[size_t(p)], x.I);
    auto evidence = [&](int p, const RingMatch& m) {
        const double g = g0[size_t(m.ring)];
        int k = 0;
        for (const auto& x : *fams[size_t(p)]) if (x.g > g * 0.95 && x.g < g * 1.05) ++k;
        const double chance = std::min(1.0, k * 2 * tolPct / 100 / 0.10);
        const double rel = imax[size_t(p)] > 0 ? (*fams[size_t(p)])[size_t(m.family)].I / imax[size_t(p)] : 0;
        return (1 - chance) * std::min(1.0, std::sqrt(rel / 0.15));
    };
    // evidence matrix E[p][r]; phases without their strong rings (low coverage) are not eligible
    std::vector<std::vector<double>> E(static_cast<size_t>(P), std::vector<double>(static_cast<size_t>(n), 0.0));
    std::vector<char> eligible(static_cast<size_t>(P), 0);
    for (int p = 0; p < P; ++p) {
        eligible[size_t(p)] = cov[size_t(p)] >= 0.5;
        for (const auto& m : sol[size_t(p)].matches)
            if (m.family >= 0) E[size_t(p)][size_t(m.ring)] = evidence(p, m);
    }
    const double perPhase = 0.8;  // Occam: a phase must explain more than this to be worth adding
    auto objective = [&](const std::vector<int>& set) {
        double v = 0;
        for (int r = 0; r < n; ++r) {
            double m = 0;
            for (int p : set) m = std::max(m, E[size_t(p)][size_t(r)] * (0.5 + cov[size_t(p)]));
            v += m;
        }
        return v - perPhase * set.size();
    };
    // greedy start …
    std::vector<int> set;
    for (int iter = 0; iter < maxPhases; ++iter) {
        int bp = -1;
        double bv = objective(set);
        for (int p = 0; p < P; ++p) {
            if (!eligible[size_t(p)] || std::find(set.begin(), set.end(), p) != set.end()) continue;
            auto t = set;
            t.push_back(p);
            const double v = objective(t);
            if (v > bv + 1e-9) { bv = v; bp = p; }
        }
        if (bp < 0) break;
        set.push_back(bp);
    }
    // … then local search: swap / remove / add while the explanation improves
    for (int round = 0; round < 30; ++round) {
        const double cur = objective(set);
        std::vector<int> bestSet = set;
        double bestV = cur;
        for (size_t i = 0; i < set.size(); ++i) {
            auto t = set;  // remove
            t.erase(t.begin() + long(i));
            if (double v = objective(t); v > bestV + 1e-9) { bestV = v; bestSet = t; }
            for (int p = 0; p < P; ++p) {  // swap
                if (!eligible[size_t(p)] || std::find(set.begin(), set.end(), p) != set.end()) continue;
                auto u = set;
                u[i] = p;
                if (double v = objective(u); v > bestV + 1e-9) { bestV = v; bestSet = u; }
            }
        }
        if (int(set.size()) < maxPhases)
            for (int p = 0; p < P; ++p) {  // add
                if (!eligible[size_t(p)] || std::find(set.begin(), set.end(), p) != set.end()) continue;
                auto u = set;
                u.push_back(p);
                if (double v = objective(u); v > bestV + 1e-9) { bestV = v; bestSet = u; }
            }
        if (bestV <= cur + 1e-9) break;
        set = bestSet;
    }
    // assignments: each ring to the phase with the strongest evidence; phases ordered by rings explained
    std::vector<std::vector<int>> own(set.size());
    for (int r = 0; r < n; ++r) {
        int bi = -1;
        double bm = 0;
        for (size_t i = 0; i < set.size(); ++i) {
            const double e = E[size_t(set[i])][size_t(r)] * (0.5 + cov[size_t(set[i])]);
            if (e > bm) { bm = e; bi = int(i); }
        }
        if (bi >= 0) { own[size_t(bi)].push_back(r); explained[size_t(r)] = 1; }
    }
    std::vector<size_t> ord(set.size());
    for (size_t i = 0; i < ord.size(); ++i) ord[i] = i;
    std::sort(ord.begin(), ord.end(), [&](size_t x, size_t y) { return own[x].size() > own[y].size(); });
    for (size_t oi : ord) {
        const int bp = set[oi];
        PhaseAssignment a;
        a.phase = bp;
        a.sol = sol[size_t(bp)];
        a.newRings = own[oi];
        a.coverage = cov[size_t(bp)];
        // alternatives: phases outside the set that explain the same rings about as well (e.g. isostructural)
        double mine = 0;
        for (int r : own[oi]) mine += E[size_t(bp)][size_t(r)];
        for (int p = 0; p < P; ++p) {
            if (!eligible[size_t(p)] || std::find(set.begin(), set.end(), p) != set.end()) continue;
            double theirs = 0;
            for (int r : own[oi]) theirs += E[size_t(p)][size_t(r)];
            if (mine > 0 && theirs >= 0.85 * mine) a.alternatives.push_back(p);
        }
        used[size_t(bp)] = 1;
        res.phases.push_back(a);
    }
    double q = objective(set);
    for (int r = 0; r < n; ++r)
        if (!explained[size_t(r)]) res.unexplained.push_back(r);
    double rms = 0;
    for (auto& a : res.phases) rms += a.sol.rmsPct;
    if (!res.phases.empty()) rms /= res.phases.size();
    *quality = q - 0.05 * rms;
    return res;
}
}  // namespace

MultiRingResult indexRingsMulti(const std::vector<const std::vector<Family>*>& fams, const std::vector<double>& gMeas, double tolPct,
                                double scaleTolPct, int maxPhases) {
    MultiRingResult best;
    if (gMeas.empty() || fams.empty()) return best;
    // candidate calibrations: nominal + the scale each phase prefers on its own (de-duplicated)
    std::vector<double> scales{1.0};
    for (const auto* f : fams) {
        RingSolution s = indexRings(*f, gMeas, tolPct, scaleTolPct);
        if (s.matched >= 2) scales.push_back(s.scale);
    }
    std::sort(scales.begin(), scales.end());
    std::vector<double> uniq;
    for (double s : scales) if (uniq.empty() || s / uniq.back() - 1 > tolPct / 300) uniq.push_back(s);
    double bestQ = -1e9;
    for (double s : uniq) {
        double q = 0;
        MultiRingResult r = greedyAtScale(fams, gMeas, tolPct, s, maxPhases, &q);
        if (q > bestQ) { bestQ = q; best = r; }
    }
    return best;
}

// ================================================================ spots
namespace {

int gcd3(int a, int b, int c) { return std::gcd(std::gcd(std::abs(a), std::abs(b)), std::abs(c)); }

void rotation(const V3& e1, const V3& e2, const V3& e3, const V3& u1, const V3& u2, const V3& u3, double R[3][3]) {
    // R = U · Eᵀ, with E = [e1 e2 e3], U = [u1 u2 u3] (columns)
    const V3 E[3] = {e1, e2, e3}, U[3] = {u1, u2, u3};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) {
            double s = 0;
            for (int k = 0; k < 3; ++k) {
                const double ur = r == 0 ? U[k].x : r == 1 ? U[k].y : U[k].z;
                const double ec = c == 0 ? E[k].x : c == 1 ? E[k].y : E[k].z;
                s += ur * ec;
            }
            R[r][c] = s;
        }
}

V2 project(const double R[3][3], const V3& g, double scale) {
    return {scale * (R[0][0] * g.x + R[0][1] * g.y + R[0][2] * g.z), scale * (R[1][0] * g.x + R[1][1] * g.y + R[1][2] * g.z)};
}

}  // namespace

std::vector<SimSpot> simulateZone(const std::vector<Reflection>& refl, const SpotSolution& s) {
    std::vector<SimSpot> out;
    for (const Reflection& r : refl) {
        if (r.h * s.uvw[0] + r.k * s.uvw[1] + r.l * s.uvw[2] != 0) continue;  // zero-order Laue zone only
        out.push_back({project(s.R, r.gc, s.scale), r.I, r.h, r.k, r.l});
    }
    return out;
}

std::vector<SpotSolution> indexSpots(const Crystal& c, const std::vector<Reflection>& refl, const std::vector<V2>& spots, double lenTolPct,
                                     double angTolDeg, double scaleTolPct, int maxSolutions) {
    std::vector<SpotSolution> sols;
    if (spots.size() < 2 || refl.empty()) return sols;
    // Reference pairs: the shortest spots are the most reliable, but one of them may be
    // spurious (beam stop edge, double diffraction, another grain) — so try several pairs
    // among the innermost spots and keep every solution.
    std::vector<int> order(spots.size());
    std::iota(order.begin(), order.end(), 0);
    auto len = [&](int i) { return std::hypot(spots[size_t(i)].x, spots[size_t(i)].y); };
    std::sort(order.begin(), order.end(), [&](int a, int b) { return len(a) < len(b); });
    struct Key {
        int matched;
        long rms, rlen, d1, d2;
        bool operator<(const Key& o) const { return std::tie(matched, rms, rlen, d1, d2) < std::tie(o.matched, o.rms, o.rlen, o.d1, o.d2); }
    };
    std::map<Key, size_t> seen;
    const int K = std::min<int>(int(order.size()), 6);
    for (int ia = 0; ia < K; ++ia)
        for (int ib = ia + 1; ib < K; ++ib) {
    const int i1 = order[size_t(ia)], i2 = order[size_t(ib)];
    {
        const V2 &a = spots[size_t(i1)], &b = spots[size_t(i2)];
        double ang = std::acos(std::clamp((a.x * b.x + a.y * b.y) / (len(i1) * len(i2)), -1.0, 1.0)) * 180 / M_PI;
        if (ang < 8 || ang > 172) continue;
    }
    const V2 g1 = spots[size_t(i1)], g2 = spots[size_t(i2)];
    const double L1 = len(i1), L2 = len(i2);
    const double angM = std::acos(std::clamp((g1.x * g2.x + g1.y * g2.y) / (L1 * L2), -1.0, 1.0));
    const double crossM = g1.x * g2.y - g1.y * g2.x;
    const double sTol = (scaleTolPct + lenTolPct) / 100.0;
    // ratio-only mode (calibration unknown): any reflection may match, only the length ratio
    // and the angle constrain the pair; limit to the lowest-order reflections
    const bool ratioOnly = scaleTolPct >= 100;
    std::vector<int> c1, c2;
    const int nLow = ratioOnly ? std::min<int>(int(refl.size()), 400) : int(refl.size());
    for (int k = 0; k < nLow; ++k) {
        if (ratioOnly || std::fabs(L1 / refl[size_t(k)].g - 1) <= sTol) c1.push_back(k);
        if (ratioOnly || std::fabs(L2 / refl[size_t(k)].g - 1) <= sTol) c2.push_back(k);
    }
    const V3 u1{g1.x / L1, g1.y / L1, 0}, nM{0, 0, crossM >= 0 ? 1.0 : -1.0};
    const V3 u2 = cross(nM, u1);
    const double angTol = angTolDeg * M_PI / 180;

    for (int a : c1)
        for (int b : c2) {
            const Reflection &r1 = refl[size_t(a)], &r2 = refl[size_t(b)];
            const double s1 = L1 / r1.g, s2 = L2 / r2.g;
            if (std::fabs(s1 / s2 - 1) * 100 > lenTolPct) continue;
            const double angC = std::acos(std::clamp(dot(r1.gc, r2.gc) / (r1.g * r2.g), -1.0, 1.0));
            if (std::fabs(angC - angM) > angTol) continue;
            int u = r1.k * r2.l - r1.l * r2.k, v = r1.l * r2.h - r1.h * r2.l, w = r1.h * r2.k - r1.k * r2.h;
            int g = gcd3(u, v, w);
            if (g == 0) continue;
            u /= g;
            v /= g;
            w /= g;
            SpotSolution s;
            const V3 e1 = r1.gc * (1 / r1.g);
            V3 n = cross(r1.gc, r2.gc);
            n = n * (1 / norm(n));
            const V3 e2 = cross(n, e1);
            rotation(e1, e2, n, u1, u2, nM, s.R);
            s.scale = (s1 + s2) / 2;
            s.uvw[0] = u;
            s.uvw[1] = v;
            s.uvw[2] = w;
            s.h1[0] = r1.h; s.h1[1] = r1.k; s.h1[2] = r1.l;
            s.h2[0] = r2.h; s.h2[1] = r2.k; s.h2[2] = r2.l;
            s.ref1 = i1;
            s.ref2 = i2;
            auto zone = simulateZone(refl, s);
            // match every measured spot, refine in-plane rotation + scale (2-D similarity), re-match
            for (int iter = 0; iter < 2; ++iter) {
                s.spotHkl.assign(spots.size(), {0, 0, 0});
                s.matched = 0;
                double se = 0, A = 0, Bc = 0, Q = 0;
                for (size_t i = 0; i < spots.size(); ++i) {
                    const V2& p = spots[i];
                    const double pl = std::hypot(p.x, p.y);
                    double bestD = 1e9;
                    const SimSpot* bz = nullptr;
                    for (const SimSpot& z : zone) {
                        double d = std::hypot(z.p.x - p.x, z.p.y - p.y);
                        if (d < bestD) { bestD = d; bz = &z; }
                    }
                    if (bz && bestD <= lenTolPct / 100 * pl + 0.002) {
                        ++s.matched;
                        s.spotHkl[i] = {bz->h, bz->k, bz->l};
                        se += std::pow(bestD / pl * 100, 2);
                        const V2 q{bz->p.x / s.scale, bz->p.y / s.scale};
                        A += q.x * p.x + q.y * p.y;
                        Bc += q.x * p.y - q.y * p.x;
                        Q += q.x * q.x + q.y * q.y;
                    }
                }
                s.rmsPct = s.matched ? std::sqrt(se / s.matched) : 1e9;
                if (iter == 1 || s.matched < 2 || Q <= 0) break;
                const double th = std::atan2(Bc, A), sc = std::hypot(A, Bc) / Q;
                if (!ratioOnly && std::fabs(sc - 1) * 100 > scaleTolPct + lenTolPct) break;
                const double ct = std::cos(th), st = std::sin(th);
                for (int col = 0; col < 3; ++col) {
                    const double x = s.R[0][col], y = s.R[1][col];
                    s.R[0][col] = ct * x - st * y;
                    s.R[1][col] = st * x + ct * y;
                }
                s.scale = sc;
                zone = simulateZone(refl, s);
            }
            s.total = int(spots.size());
            if (s.matched < 2) continue;
            // symmetry-equivalent solutions give identical numbers: keep one, with the nicest indices
            Key key{s.matched, std::lround(s.rmsPct * 100), std::lround(norm(c.rvec(u, v, w)) * 1000), std::lround(1e4 / r1.g),
                    std::lround(1e4 / r2.g)};
            auto nice = [](const SpotSolution& x) {
                int neg = (x.uvw[0] < 0) + (x.uvw[1] < 0) + (x.uvw[2] < 0);
                return std::abs(x.uvw[0]) + std::abs(x.uvw[1]) + std::abs(x.uvw[2]) + neg * 0.5 +
                       ((x.h1[0] < 0) + (x.h1[1] < 0) + (x.h1[2] < 0)) * 0.1;
            };
            auto it = seen.find(key);
            if (it == seen.end()) {
                seen[key] = sols.size();
                sols.push_back(s);
            } else if (nice(s) < nice(sols[it->second])) {
                sols[it->second] = s;
            }
        }
        }
    std::sort(sols.begin(), sols.end(), [](const SpotSolution& a, const SpotSolution& b) {
        if (a.matched != b.matched) return a.matched > b.matched;
        if (std::fabs(a.rmsPct - b.rmsPct) > 1e-9) return a.rmsPct < b.rmsPct;
        return std::fabs(a.scale - 1) < std::fabs(b.scale - 1);
    });
    // One entry per zone-axis family (same real-space length and match count = same zone
    // seen through different reference pairs); the best-ranked one is kept.
    {
        std::vector<SpotSolution> uniq;
        for (const SpotSolution& s : sols) {
            const double L = norm(c.rvec(s.uvw[0], s.uvw[1], s.uvw[2]));
            bool dup = false;
            for (const SpotSolution& u : uniq)
                if (std::fabs(norm(c.rvec(u.uvw[0], u.uvw[1], u.uvw[2])) - L) < 1e-3 * L &&
                    std::fabs(u.scale - s.scale) < 0.02 * s.scale) { dup = true; break; }
            if (!dup) uniq.push_back(s);
        }
        sols.swap(uniq);
    }
    if (int(sols.size()) > maxSolutions) sols.resize(size_t(maxSolutions));
    return sols;
}

}  // namespace Cryst
