// SAED workspace, part 2: finding candidate phases for unknown / multiphase samples, and phase packs.
//
// Find phases: elements (typed or from EDX) → candidates from the local library (incl. installed
// packs; exact structure factors) and from COD (every element subset up to N elements; query
// results cached for offline reuse; ranked from cell + space group by lattice-allowed rings) →
// the user ticks candidates → missing CIFs are downloaded into the library → multi-phase indexing.
#include "SaedTab.h"
#include "Theme.h"
#include "core/Xray.h"
#include "io/CifLibrary.h"
#include <QApplication>
#include <QCheckBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <cmath>
#include <set>

namespace {

QSet<QString> formulaElements(QString f) {
    QSet<QString> s;
    static const QRegularExpression re("([A-Z][a-z]?)");
    auto it = re.globalMatch(f.remove(QRegularExpression("[^A-Za-z0-9. ]")));
    while (it.hasNext()) {
        const QString e = it.next().captured(1);
        if (Xray::zOf(e) > 0) s.insert(e);
    }
    return s;
}

QStringList parseElements(const QString& text, QStringList* bad) {
    QStringList out;
    for (QString t : text.split(QRegularExpression("[\\s,;+]+"), Qt::SkipEmptyParts)) {
        if (t.size() > 2) { if (bad) *bad << t; continue; }
        t = t.left(1).toUpper() + t.mid(1).toLower();
        if (Xray::zOf(t) > 0) { if (!out.contains(t)) out << t; }
        else if (bad) *bad << t;
    }
    return out;
}

void combos(const QStringList& els, int k, int start, QStringList& cur, QList<QStringList>& out) {
    if (cur.size() == k) { out << cur; return; }
    for (int i = start; i < els.size(); ++i) {
        cur << els[i];
        combos(els, k, i + 1, cur, out);
        cur.removeLast();
    }
}

QTableWidget* finderTable() {
    auto* t = new QTableWidget(0, 7);
    t->setHorizontalHeaderLabels({"Use", "Phase", "Formula", "Space group", "Source", "Rings", "Score"});
    t->verticalHeader()->hide();
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    Theme::makeColumnsResizable(t);
    return t;
}

}  // namespace

void SaedTab::setElementSuggestion(std::function<QStringList()> f) {
    m_edxElements = std::move(f);
    if (m_edxBtn) m_edxBtn->setEnabled(bool(m_edxElements));
}

bool SaedTab::hasPhase(const QString& source) const {
    for (const auto& p : m_phases)
        if (p.c.source == source) return true;
    return false;
}

QWidget* SaedTab::buildFinder() {
    auto* g = new QGroupBox("Find phases (unknown / multiphase sample)");
    g->setCheckable(true);
    g->setChecked(false);  // collapsed until needed
    g->setStyleSheet(Theme::css("QGroupBox { color:#3fd3ff; font-weight:600; border:1px solid #334052; border-radius:6px; margin-top:10px; padding-top:6px; }"
                     "QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 4px; }"));
    auto* body = new QWidget;
    auto* outer = new QVBoxLayout(g);
    outer->setContentsMargins(6, 4, 6, 6);
    outer->addWidget(body);
    body->setVisible(false);
    connect(g, &QGroupBox::toggled, body, &QWidget::setVisible);
    auto* v = new QVBoxLayout(body);
    v->setContentsMargins(0, 0, 0, 0);

    auto* eh = new QHBoxLayout;
    m_finderElems = new QLineEdit;
    m_finderElems->setPlaceholderText("Elements, e.g.  Li Co Ni Mn O C Al Cu");
    m_finderElems->setToolTip("Elements that may be present. Light elements invisible in EDX (Li, Be, B, H) must be added by hand.\n"
                              "Candidates are made of these elements only (any subset, up to the maximum below).");
    m_edxBtn = new QPushButton("From EDX");
    m_edxBtn->setToolTip("Use the elements selected in the EDX analysis of this experiment");
    m_edxBtn->setEnabled(bool(m_edxElements));
    eh->addWidget(new QLabel("Elements"));
    eh->addWidget(m_finderElems, 1);
    eh->addWidget(m_edxBtn);
    v->addLayout(eh);
    connect(m_edxBtn, &QPushButton::clicked, this, [this] {
        if (!m_edxElements) return;
        QStringList e = m_edxElements();
        if (e.isEmpty()) { m_finderStatus->setText("No elements selected in the EDX analysis of this experiment."); return; }
        QStringList cur = parseElements(m_finderElems->text(), nullptr);
        for (const QString& x : e) if (!cur.contains(x)) cur << x;
        m_finderElems->setText(cur.join(' '));
        m_finderStatus->setText("Added EDX elements. Add light elements EDX cannot see (e.g. Li) if they may be present.");
    });

    auto* oh = new QHBoxLayout;
    m_finderLib = new QCheckBox("Library + packs");
    m_finderLib->setChecked(true);
    m_finderLib->setToolTip("Your local phase library (incl. installed packs) — instant, offline, exact structure factors");
    m_finderCod = new QCheckBox("COD online");
    m_finderCod->setChecked(true);
    m_finderCod->setToolTip("Crystallography Open Database: one query per element combination (cached for offline reuse).\n"
                            "Ranked from cell + space group first; the best ones are downloaded when you add them.");
    m_finderMaxEl = new QSpinBox;
    m_finderMaxEl->setRange(1, 5);
    m_finderMaxEl->setValue(3);
    m_finderMaxEl->setToolTip("Maximum number of different elements in one phase (COD query combinations)");
    m_finderTop = new QSpinBox;
    m_finderTop->setRange(1, 40);
    m_finderTop->setValue(10);
    m_finderTop->setToolTip("How many of the best candidates are pre-ticked");
    oh->addWidget(m_finderLib);
    oh->addWidget(m_finderCod);
    oh->addStretch();
    oh->addWidget(new QLabel("≤ elements/phase"));
    oh->addWidget(m_finderMaxEl);
    oh->addWidget(new QLabel("tick top"));
    oh->addWidget(m_finderTop);
    v->addLayout(oh);

    auto* bh = new QHBoxLayout;
    m_finderGo = new QPushButton("Find candidate phases");
    m_finderGo->setStyleSheet(Theme::css("font-weight:600;"));
    m_finderGo->setToolTip("Rank phases by how well they explain the measured rings (or spot d-spacings).\nDetects rings / spots first if needed.");
    auto* addIdx = new QPushButton("Add ticked && index");
    addIdx->setToolTip("Add the ticked candidates (downloading CIFs from COD into your library) and run multi-phase indexing");
    bh->addWidget(m_finderGo, 1);
    bh->addWidget(addIdx, 1);
    v->addLayout(bh);
    connect(m_finderGo, &QPushButton::clicked, this, [this] {
        if (m_finderPending > 0) {  // Cancel
            for (auto& r : m_finderReplies) if (r) r->abort();
            return;
        }
        findPhases();
    });
    connect(addIdx, &QPushButton::clicked, this, &SaedTab::addCheckedAndIndex);

    m_finderTable = finderTable();
    m_finderTable->setMinimumHeight(150);
    m_finderTable->hide();
    v->addWidget(m_finderTable);
    m_finderStatus = new QLabel;
    m_finderStatus->setWordWrap(true);
    m_finderStatus->setStyleSheet(Theme::css("color:#8a98ad; font-size:8.5pt;"));
    v->addWidget(m_finderStatus);
    return g;
}

std::vector<double> SaedTab::measuredG() const {
    const double px = pxInvA();
    std::vector<double> g;
    if (m_mode->currentIndex() == 1) {
        for (double r : m_ringsPx) g.push_back(r * px);
    } else {
        for (const QPointF& s : m_spots) g.push_back(gLen(s));
        std::sort(g.begin(), g.end());
        std::vector<double> u;  // Friedel pairs / symmetry equivalents share |g|
        for (double x : g) if (x > 0 && (u.empty() || x / u.back() - 1 > 0.008)) u.push_back(x);
        g.swap(u);
    }
    std::sort(g.begin(), g.end());
    return g;
}

void SaedTab::findPhases() {
    QStringList bad;
    const QStringList els = parseElements(m_finderElems->text(), &bad);
    if (!bad.isEmpty()) { m_finderStatus->setText("Not elements: " + bad.join(", ")); return; }
    // measured data first (detect automatically if needed)
    if (measuredG().size() < 2) {
        if (m_mode->currentIndex() == 1) detectRings(); else detectSpots();
    }
    if (measuredG().size() < 2) { m_finderStatus->setText("Need at least two rings / spot spacings."); return; }
    if (m_finderCod->isChecked() && els.isEmpty()) {
        m_finderStatus->setText("Give the elements that may be present (or untick COD to rank your whole library).");
        return;
    }
    m_cands.clear();
    delete m_codPool;
    m_codPool = new QJsonArray;
    if (!m_finderCod->isChecked()) { rankCandidates(); return; }

    // COD: one query per element subset (exactly those elements), cached on disk
    QList<QStringList> subsets;
    for (int k = 1; k <= std::min<int>(m_finderMaxEl->value(), int(els.size())); ++k) {
        QStringList cur;
        combos(els, k, 0, cur, subsets);
    }
    const QString cacheDir = CifLibrary::instance().dir() + "/cod_queries";
    QDir().mkpath(cacheDir);
    m_finderReplies.clear();
    m_finderPending = 0;
    int cached = 0;
    const qint64 start = QDateTime::currentMSecsSinceEpoch();
    const int total = int(subsets.size());
    auto progress = [this, total, start] {
        m_finderStatus->setText(QString("COD: %1 of %2 element combinations answered … %3 s  (the database is slow; cached for next time)")
                                    .arg(total - m_finderPending).arg(total).arg((QDateTime::currentMSecsSinceEpoch() - start) / 1000));
    };
    for (QStringList sub : subsets) {
        sub.sort();
        const QString file = cacheDir + "/" + sub.join('-') + ".json";
        QFileInfo fi(file);
        if (fi.exists() && fi.lastModified().daysTo(QDateTime::currentDateTime()) < 90) {
            QFile f(file);
            if (f.open(QIODevice::ReadOnly))
                for (const QJsonValue& v : QJsonDocument::fromJson(f.readAll()).array()) m_codPool->append(v);
            ++cached;
            continue;
        }
        QUrlQuery q;
        q.addQueryItem("format", "json");
        for (int i = 0; i < sub.size(); ++i) q.addQueryItem(QString("el%1").arg(i + 1), sub[i]);
        q.addQueryItem("strictmin", QString::number(sub.size()));
        q.addQueryItem("strictmax", QString::number(sub.size()));
        QUrl url("https://www.crystallography.net/cod/result");
        url.setQuery(q);
        QNetworkRequest req(url);
        req.setHeader(QNetworkRequest::UserAgentHeader, "OpenTEM/" BV_VERSION);
        req.setTransferTimeout(180000);
        QNetworkReply* r = m_net->get(req);
        m_finderReplies << r;
        ++m_finderPending;
        connect(r, &QNetworkReply::finished, this, [this, r, file, progress] {
            r->deleteLater();
            if (r->error() == QNetworkReply::NoError) {
                const QByteArray data = r->readAll();
                const QJsonDocument doc = QJsonDocument::fromJson(data);
                if (doc.isArray()) {
                    for (const QJsonValue& v : doc.array()) m_codPool->append(v);
                    QSaveFile f(file);
                    if (f.open(QIODevice::WriteOnly)) { f.write(data); f.commit(); }
                }
            }
            if (--m_finderPending == 0) {
                m_finderGo->setText("Find candidate phases");
                rankCandidates();
            } else {
                progress();
            }
        });
    }
    if (m_finderPending == 0) { rankCandidates(); return; }
    m_finderGo->setText("Cancel");
    progress();
    if (cached) m_finderStatus->setText(m_finderStatus->text() + QString("  (%1 from cache)").arg(cached));
    rankCandidates();  // library results already while COD answers
}

void SaedTab::rankCandidates() {
    const std::vector<double> g = measuredG();
    if (g.size() < 2) return;
    const QStringList els = parseElements(m_finderElems->text(), nullptr);
    const QSet<QString> allowed(els.begin(), els.end());
    const double tol = m_mode->currentIndex() == 1 ? m_ringTol->value() : m_lenTol->value();
    const double calTol = (m_mode->currentIndex() == 1 ? m_ringUnknownCal->isChecked() : m_unknownCal->isChecked()) ? 30.0
                          : (m_mode->currentIndex() == 1 ? m_ringCalTol->value() : m_calTol->value());
    const double gmax = g.back() * 1.08;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    m_cands.clear();
    QSet<QString> libCod;
    // library (exact structure factors)
    if (m_finderLib->isChecked()) {
        auto& lib = CifLibrary::instance();
        for (const auto& e : lib.entries()) {
            if (e.key.startsWith("COD_")) libCod.insert(e.key.mid(4));
            const QSet<QString> fe = formulaElements(e.formula);
            if (!allowed.isEmpty() && (fe.isEmpty() || !allowed.contains(fe))) continue;
            auto c = lib.load(e.key);
            if (!c) continue;
            auto fam = Cryst::families(Cryst::reflections(*c, gmax));
            std::vector<double> fg;
            for (const auto& f : fam) if (f.I >= 0.02) fg.push_back(f.g);  // rings strong enough to be seen
            const auto sc = Cryst::screenRings(fg, g, tol, calTol);
            if (sc.matched < 2) continue;
            m_cands.push_back({true, e.key, e.name, e.formula, e.spaceGroup, "★ " + (e.tags.isEmpty() ? e.source : e.tags.join(", ")), "structure", sc.score, sc.matched});
        }
    }
    // COD (cell + space group only), one representative per (formula, space group, cell)
    if (m_codPool) {
        QSet<QString> seen;
        for (const QJsonValue& v : *m_codPool) {
            const QJsonObject o = v.toObject();
            const QString id = o["file"].toVariant().toString();
            if (libCod.contains(id)) continue;  // already ranked exactly from the library
            QString formula = o["formula"].toString();
            formula.remove(QRegularExpression("^-\\s*|\\s*-$"));
            if (!allowed.isEmpty() && !allowed.contains(formulaElements(formula))) continue;
            const double a = o["a"].toVariant().toDouble(), b = o["b"].toVariant().toDouble(), c = o["c"].toVariant().toDouble();
            const double al = o["alpha"].toVariant().toDouble(), be = o["beta"].toVariant().toDouble(), ga = o["gamma"].toVariant().toDouble();
            if (!(a > 0 && b > 0 && c > 0 && al > 0 && be > 0 && ga > 0)) continue;
            if (a * b * c > 6000) continue;  // huge cells: rings everywhere, screening is meaningless
            const QString sg = o["sg"].toString();
            const QString key = formula + "|" + sg + "|" + QString::number(std::round(a * 50)) + "|" + QString::number(std::round(b * 50)) + "|" +
                                QString::number(std::round(c * 50));
            if (seen.contains(key)) continue;
            seen.insert(key);
            const auto lg = Cryst::latticeRingG(a, b, c, al, be, ga, sg, gmax);
            const auto sc = Cryst::screenRings(lg, g, tol, calTol);
            if (sc.matched < 2) continue;
            QString name = o["mineral"].toString();
            if (name.isEmpty()) name = o["chemname"].toString();
            if (name.isEmpty()) name = formula;
            m_cands.push_back({false, id, name, formula, sg, "COD " + id, "lattice", sc.score, sc.matched});
        }
    }
    QApplication::restoreOverrideCursor();
    std::sort(m_cands.begin(), m_cands.end(), [](const Cand& x, const Cand& y) {
        if (std::fabs(x.score - y.score) > 1e-9) return x.score > y.score;
        if (x.lib != y.lib) return x.lib;  // prefer what is already local
        return x.rings > y.rings;
    });
    if (m_cands.size() > 150) m_cands.resize(150);
    // table, top candidates pre-ticked
    const double best = m_cands.empty() ? 0 : m_cands.front().score;
    m_finderTable->setRowCount(int(m_cands.size()));
    for (int i = 0; i < int(m_cands.size()); ++i) {
        const Cand& c = m_cands[size_t(i)];
        auto* use = new QTableWidgetItem;
        use->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        use->setCheckState(i < m_finderTop->value() && c.score >= 0.4 * best ? Qt::Checked : Qt::Unchecked);
        m_finderTable->setItem(i, 0, use);
        const QStringList vals{c.name, c.formula, c.sg, c.source, QString::number(c.rings), QString::number(c.score, 'f', 2)};
        for (int k = 0; k < vals.size(); ++k) {
            auto* it = new QTableWidgetItem(vals[k]);
            it->setTextAlignment(Qt::AlignVCenter | (k >= 4 ? Qt::AlignRight : Qt::AlignLeft));
            if (c.lib) it->setForeground(QColor(255, 204, 51));
            m_finderTable->setItem(i, k + 1, it);
        }
        m_finderTable->item(i, 6)->setToolTip(c.method == "lattice" ? "Ranked from cell + space group (COD metadata); exact check after adding"
                                                                     : "Ranked with structure factors (library)");
    }
    m_finderTable->setVisible(!m_cands.empty());
    if (!m_cands.empty()) Theme::autofitColumns(m_finderTable);
    int nLib = 0;
    for (const auto& c : m_cands) nLib += c.lib;
    if (m_finderPending == 0)
        m_finderStatus->setText(m_cands.empty() ? "No candidate explains at least two of the measured spacings. Check calibration / elements, or allow more elements per phase."
                                                : QString("%1 candidates (%2 from your library ★, %3 from COD) for %4 measured spacings. The best are ticked — "
                                                          "adjust, then \"Add ticked & index\".")
                                                      .arg(m_cands.size()).arg(nLib).arg(int(m_cands.size()) - nLib).arg(g.size()));
}

void SaedTab::addCheckedAndIndex() {
    QStringList libKeys, codIds;
    for (int i = 0; i < m_finderTable->rowCount() && i < int(m_cands.size()); ++i) {
        if (m_finderTable->item(i, 0)->checkState() != Qt::Checked) continue;
        const Cand& c = m_cands[size_t(i)];
        (c.lib ? libKeys : codIds) << c.ref;
    }
    if (libKeys.isEmpty() && codIds.isEmpty()) { m_finderStatus->setText("Tick at least one candidate."); return; }
    // only the chosen phases take part in this indexing
    for (auto& p : m_phases) p.on = false;
    auto& lib = CifLibrary::instance();
    for (const QString& k : libKeys) {
        const auto* e = lib.find(k);
        bool found = false;
        for (auto& p : m_phases)
            if (e && p.c.source == e->source) { p.on = true; found = true; }
        if (!found) addFromLibrary(k);
    }
    auto finish = [this] {
        refreshPhaseList();
        if (m_mode->currentIndex() == 1) {
            m_multiPhase->setChecked(true);
            indexRings();
        } else {
            m_multiGrain->setChecked(true);
            indexSpots();
        }
        m_finderStatus->setText(m_finderStatus->text() + "  Indexed with the ticked phases — see the status light and tables.");
    };
    if (codIds.isEmpty()) { finish(); return; }
    auto left = std::make_shared<int>(int(codIds.size()));
    auto failed = std::make_shared<QStringList>();
    m_finderStatus->setText(QString("Downloading %1 structure(s) from COD into your library …").arg(codIds.size()));
    for (const QString& id : codIds) {
        if (hasPhase("COD " + id)) {
            for (auto& p : m_phases) if (p.c.source == "COD " + id) p.on = true;
            if (--*left == 0) finish();
            continue;
        }
        fetchCod(id, [this, id, left, failed, finish](bool ok) {
            if (!ok) *failed << id;
            if (--*left == 0) {
                if (!failed->isEmpty()) m_finderStatus->setText("Could not download COD " + failed->join(", ") + ".");
                finish();
            }
        });
    }
}

void SaedTab::openPacks() {
    auto& lib = CifLibrary::instance();
    QDialog dlg(this);
    dlg.setWindowTitle("Phase packs");
    dlg.resize(820, 520);
    auto* v = new QVBoxLayout(&dlg);
    auto* intro = new QLabel("A pack is a named set of phases for a material system. Built-in packs ship their structures "
                             "(no internet needed); save your own from the current candidate phases.");
    intro->setWordWrap(true);
    intro->setStyleSheet(Theme::css("color:#8a98ad;"));
    v->addWidget(intro);
    auto* t = new QTableWidget(0, 4);
    t->setHorizontalHeaderLabels({"Pack", "Phases", "In library", "Type"});
    t->verticalHeader()->hide();
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    Theme::makeColumnsResizable(t);
    v->addWidget(t, 1);
    auto* desc = new QLabel;
    desc->setWordWrap(true);
    desc->setTextFormat(Qt::RichText);
    desc->setMinimumHeight(110);
    desc->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    v->addWidget(desc);
    QList<CifLibrary::Pack> packs;
    auto fill = [&] {
        packs = lib.packs();
        t->setRowCount(int(packs.size()));
        for (int i = 0; i < int(packs.size()); ++i) {
            const auto& p = packs[i];
            const QStringList vals{p.name, QString::number(p.phases.size()), QString("%1/%2").arg(p.installed).arg(p.phases.size()), p.builtin ? "built-in" : "yours"};
            for (int k = 0; k < 4; ++k) {
                auto* it = new QTableWidgetItem(vals[k]);
                if (k == 0) it->setForeground(p.builtin ? Theme::accent() : QColor(255, 204, 51));
                t->setItem(i, k, it);
            }
        }
        if (t->rowCount()) Theme::autofitColumns(t);
    };
    auto showDesc = [&] {
        const int r = t->currentRow();
        if (r < 0 || r >= packs.size()) { desc->clear(); return; }
        const auto& p = packs[r];
        QMap<QString, QStringList> groups;
        for (const auto& ph : p.phases) groups[ph.group.isEmpty() ? "Phases" : ph.group] << ph.label;
        QString html = "<p>" + p.description.toHtmlEscaped() + "</p>";
        for (auto it = groups.begin(); it != groups.end(); ++it)
            html += Theme::css("<b style='color:#3fd3ff'>") + it.key().toHtmlEscaped() + ":</b> " + it.value().join(", ").toHtmlEscaped() + "<br>";
        desc->setText(html);
    };
    fill();
    connect(t, &QTableWidget::currentCellChanged, &dlg, showDesc);
    if (t->rowCount()) t->selectRow(0);
    showDesc();

    auto* h = new QHBoxLayout;
    auto* add = new QPushButton("Add pack to candidates");
    add->setStyleSheet(Theme::css("font-weight:600;"));
    add->setToolTip("Install the pack into your library if needed and tick all its phases as candidates");
    auto* inst = new QPushButton("Install to library");
    auto* save = new QPushButton("Save current candidates as pack…");
    save->setToolTip("Make your own pack (for any material system) from the phases in the candidate list");
    auto* del = new QPushButton("Delete pack");
    h->addWidget(add);
    h->addWidget(inst);
    h->addWidget(save);
    h->addWidget(del);
    h->addStretch();
    v->addLayout(h);
    auto install = [&](bool addToCandidates) {
        const int r = t->currentRow();
        if (r < 0 || r >= packs.size()) return;
        QStringList missing;
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const QStringList keys = lib.installPack(packs[r], &missing);
        QApplication::restoreOverrideCursor();
        if (addToCandidates) {
            for (auto& p : m_phases) p.on = false;  // the pack replaces the current selection
            for (const QString& k : keys) {
                const auto* e = lib.find(k);
                bool found = false;
                for (auto& p : m_phases)
                    if (e && p.c.source == e->source) { p.on = true; found = true; }
                if (!found) addFromLibrary(k);
            }
            refreshPhaseList();
        }
        fill();
        t->selectRow(r);
        QString msg = QString("%1: %2 phase(s) in your library%3.").arg(packs[r].name).arg(keys.size()).arg(addToCandidates ? " and ticked as candidates" : "");
        if (!missing.isEmpty()) msg += "\nNot available: " + missing.join(", ");
        status(msg);
        if (addToCandidates) {
            dlg.accept();
            // index straight away if there is something to index
            if (m_mode->currentIndex() == 1 && !m_ringsPx.empty()) { m_multiPhase->setChecked(true); indexRings(); }
            else if (m_mode->currentIndex() == 0 && m_spots.size() >= 2) indexSpots();
        }
    };
    connect(add, &QPushButton::clicked, &dlg, [&] { install(true); });
    connect(inst, &QPushButton::clicked, &dlg, [&] { install(false); });
    connect(save, &QPushButton::clicked, &dlg, [&] {
        if (m_phases.empty()) { QMessageBox::information(&dlg, "Phase packs", "Add some candidate phases first."); return; }
        bool ok = false;
        const QString name = QInputDialog::getText(&dlg, "Save pack", "Pack name (e.g. \"Ni superalloy\", \"Steel slag\"):", QLineEdit::Normal, QString(), &ok);
        if (!ok || name.trimmed().isEmpty()) return;
        const QString d = QInputDialog::getMultiLineText(&dlg, "Save pack", "Description (optional):");
        QList<CifLibrary::PackPhase> phs;
        for (const auto& p : m_phases) {
            // every candidate must live in the library (so the pack works offline)
            QString key;
            for (const auto& e : lib.entries())
                if (e.source == p.c.source) { key = e.key; break; }
            if (key.isEmpty()) continue;
            CifLibrary::PackPhase ph;
            ph.key = key;
            ph.cod = key.startsWith("COD_") ? key.mid(4) : QString();
            ph.label = p.c.name;
            phs << ph;
        }
        QString err;
        if (!lib.savePack(name.trimmed(), d, phs, &err)) { QMessageBox::warning(&dlg, "Save pack", err); return; }
        fill();
        status(QString("Saved pack \"%1\" with %2 phases.").arg(name.trimmed()).arg(phs.size()));
    });
    connect(del, &QPushButton::clicked, &dlg, [&] {
        const int r = t->currentRow();
        if (r < 0 || r >= packs.size()) return;
        if (packs[r].builtin) { QMessageBox::information(&dlg, "Phase packs", "Built-in packs cannot be deleted."); return; }
        if (QMessageBox::question(&dlg, "Phase packs", "Delete the pack \"" + packs[r].name + "\"? (Its phases stay in your library.)") != QMessageBox::Yes) return;
        lib.deletePack(packs[r]);
        fill();
    });
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    v->addWidget(bb);
    dlg.exec();
}
