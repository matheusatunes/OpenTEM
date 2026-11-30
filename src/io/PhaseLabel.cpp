#include "PhaseLabel.h"
#include "CifLibrary.h"
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <cmath>

namespace PhaseLabel {

namespace {
QChar sub(QChar d) { return QChar(0x2080 + (d.unicode() - '0')); }

bool isFormulaWord(const QString& w) {
    static const QRegularExpression re(R"(^(?:[A-Z][a-z]?|\(|\)|,|\d+(?:\.\d+)?)+$)");
    if (!re.match(w).hasMatch()) return false;
    int caps = 0;
    for (QChar c : w) caps += c.isUpper();
    return caps >= 2 || w.contains('(');
}

QString subscriptWord(const QString& w) {
    QString o;
    for (int i = 0; i < w.size(); ++i) {
        const QChar c = w[i];
        const bool afterSymbol = i > 0 && (w[i - 1].isLetter() || w[i - 1] == ')' || w[i - 1].isDigit() || w[i - 1] == '.');
        if (c.isDigit() && afterSymbol) o += sub(c);
        else if (c == '.' && i > 0 && w[i - 1].isDigit() && i + 1 < w.size() && w[i + 1].isDigit()) o += '.';
        else o += c;
    }
    return o;
}

struct PackIndex {
    QHash<QString, QString> byKey, byFile;
};
const PackIndex& packIndex() {
    static PackIndex idx = [] {
        PackIndex p;
        for (const auto& pack : CifLibrary::instance().packs())
            for (const auto& ph : pack.phases) {
                if (ph.label.isEmpty()) continue;
                if (!ph.key.isEmpty()) p.byKey.insert(ph.key, ph.label);
                if (!ph.cod.isEmpty()) p.byKey.insert("COD_" + ph.cod, ph.label), p.byFile.insert(ph.cod + ".cif", ph.label);
                if (!ph.file.isEmpty()) p.byFile.insert(ph.file, ph.label);
            }
        return p;
    }();
    return idx;
}
}  // namespace

QString subscriptFormulas(const QString& text) {
    QStringList words = text.split(' ');
    for (QString& w : words)
        if (isFormulaWord(w)) w = subscriptWord(w);
    return words.join(' ');
}

QString clean(const QString& packLabel) {
    QString s = packLabel;
    // remarks in parentheses preceded by a space: "(fcc matrix)", "(model)", "(a = 14.16 Å)"
    static const QRegularExpression remark(R"(\s+\([^()]*\))");
    s.replace(remark, QString());
    s = s.simplified();
    return subscriptFormulas(s);
}

QString fromCrystal(const Cryst::Crystal& c) {
    static const QRegularExpression tok(R"(([A-Z][a-z]?)\s*([0-9.]*))");
    QList<QPair<QString, double>> el;
    auto it = tok.globalMatch(c.formula);
    while (it.hasNext()) {
        auto m = it.next();
        el.append({m.captured(1), m.captured(2).isEmpty() ? 1.0 : m.captured(2).toDouble()});
    }
    if (el.isEmpty()) return c.name.isEmpty() ? QString("?") : c.name;
    auto build = [&](double div, int decimals) {
        QString f;
        for (const auto& [e, n] : el) {
            const double v = n / div;
            f += e;
            if (std::abs(v - 1) > 0.05) f += QString::number(v, 'f', std::abs(v - std::round(v)) < 0.05 ? 0 : decimals);
        }
        return subscriptWord(f);
    };
    bool integer = true;
    double mn = 1e9;
    for (const auto& [e, n] : el) integer &= std::abs(n - std::round(n)) < 0.02, mn = std::min(mn, n);
    if (integer) return build(1, 0);
    bool reducedInt = true;
    for (const auto& [e, n] : el) reducedInt &= std::abs(n / mn - std::round(n / mn)) < 0.05;
    if (reducedInt) return build(mn, 0);
    if (!c.name.isEmpty() && c.name.size() <= 30) return c.name;
    return build(mn, 1);
}

QString forPhase(const Cryst::Crystal& c, const QString& key) {
    const auto& idx = packIndex();
    if (auto it = idx.byKey.constFind(key); it != idx.byKey.constEnd()) return clean(*it);
    const QString file = QFileInfo(key).fileName();
    if (auto it = idx.byFile.constFind(file); it != idx.byFile.constEnd()) return clean(*it);
    if (const auto* e = CifLibrary::instance().find(key)) {
        const QString of = QFileInfo(e->origin).fileName();
        if (auto it = idx.byFile.constFind(of); it != idx.byFile.constEnd()) return clean(*it);
    }
    return fromCrystal(c);
}

QString spaceGroup(const QString& hm) {
    QString s = hm;
    const int colon = s.indexOf(':');
    if (colon >= 0) s.truncate(colon);
    s.remove(' ');
    // screw axes: 21, 31, 32, 41, 42, 43, 61 … 65 (second digit smaller than the first)
    QString o;
    for (int i = 0; i < s.size(); ++i) {
        o += s[i];
        if (i + 1 < s.size() && s[i].isDigit() && s[i + 1].isDigit() && s[i + 1] < s[i] && (i == 0 || s[i - 1] != '-')) {
            o += sub(s[i + 1]);
            ++i;
        }
    }
    return o;
}

QString subtitle(const Cryst::Crystal& c, const QString& source) {
    auto L = [](double v) { return QString::number(v, 'f', v >= 10 ? 2 : 3); };
    const bool ab = std::abs(c.a - c.b) < 1e-3, bc = std::abs(c.b - c.c) < 1e-3;
    const bool right = std::abs(c.alpha - 90) < 0.01 && std::abs(c.beta - 90) < 0.01 && std::abs(c.gamma - 90) < 0.01;
    const bool hex = std::abs(c.gamma - 120) < 0.01 && ab;
    QString cell;
    if (right && ab && bc) cell = "a " + L(c.a) + " Å";
    else if ((right && ab) || hex) cell = "a " + L(c.a) + ", c " + L(c.c) + " Å";
    else if (right) cell = "a " + L(c.a) + ", b " + L(c.b) + ", c " + L(c.c) + " Å";
    else cell = "a " + L(c.a) + ", b " + L(c.b) + ", c " + L(c.c) + " Å, β " + QString::number(c.beta, 'f', 1) + "°";
    QStringList parts{spaceGroup(c.spaceGroup), cell};
    if (!source.isEmpty()) parts << source;
    return parts.join("  ·  ");
}

}  // namespace PhaseLabel
