#include "Theme.h"
#include <QHeaderView>
#include <QMenu>
#include <QTableView>
#include <QApplication>
#include <QFont>
#include <QPalette>
#include <QStyleFactory>
#include <QDir>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QStandardPaths>
#include <QSettings>
#include <QRegularExpression>
#include <QFontDatabase>
#include <QHash>

namespace Theme {

// Every inline style sheet and paint colour in the source is written in the "source" palette below (blue-grey
// dark); each theme maps those source colours to its own. Unlisted colours stay as written.
struct Roles {
    const char *deep, *title, *panel, *hover, *sep, *toolbar, *canvas, *base, *alt, *line, *border, *btnHover,
        *indBorder, *text, *textMid, *textDim, *accent, *accentHi, *accentLo, *highlight, *checked, *accent2,
        *infoBg, *infoText;
};

struct Def {
    QString key, label;
    bool light = false;
    QString font;                   // empty: Inter
    QHash<QString, QString> map;    // source hex (lower case) → theme hex
};

static QHash<QString, QString> fromRoles(const Roles& r) {
    return {{"#18202a", r.deep}, {"#1f2834", r.title}, {"#222c39", r.panel}, {"#2a3646", r.hover}, {"#2b3644", r.sep},
            {"#1d2631", r.toolbar}, {"#161d26", r.canvas}, {"#1b232e", r.base}, {"#202a36", r.alt}, {"#334052", r.line},
            {"#3a4a5e", r.border}, {"#32425a", r.btnHover}, {"#5a6b82", r.indBorder}, {"#d8e0ec", r.text},
            {"#a9b6c8", r.textMid}, {"#8a98ad", r.textDim}, {"#3fd3ff", r.accent}, {"#4fe0ff", r.accentHi},
            {"#1792c4", r.accentLo}, {"#1f6f93", r.highlight}, {"#174a62", r.checked}, {"#b26bff", r.accent2},
            {"#1c2430", r.title}, {"#c9d4e3", r.textMid}, {"#173a5e", r.infoBg}, {"#d8ecff", r.infoText},
            {"#ecf1f8", r.text}, {"#9aa8bd", r.textMid}, {"#c4cedc", r.textMid}, {"#2b3a4c", r.btnHover},
            {"#6b7a8f", r.indBorder}};
}

static const QList<Def>& defs() {
    static const QList<Def> d = [] {
        QList<Def> v;
        //                deep       title      panel      hover      sep        toolbar    canvas     base       alt
        //                line       border     btnHover   indBorder  text       textMid    textDim    accent     accentHi
        //                accentLo   highlight  checked    accent2    infoBg     infoText
        v.push_back({"dark", "Dark — graphite, X-MAT orange", false, {}, fromRoles({
            "#141414", "#1e1e1f", "#232324", "#2f2f31", "#2c2c2e", "#1b1b1c", "#111112", "#1a1a1b", "#1f1f20",
            "#3a3a3d", "#47474b", "#3a3a3d", "#6b6b70", "#e8e4df", "#b8b2ab", "#9b958e", "#e2601e", "#f07a38",
            "#b2470f", "#a8430f", "#4a2512", "#f2a65a", "#4a2a14", "#ffe3cf"})});
        Def light{"light", "Light", true, {}, {}};
        for (const auto& [a, b] : QList<QPair<QString, QString>>{
                 {"#18202a", "#e3e8ef"}, {"#1f2834", "#e6ebf1"}, {"#222c39", "#ffffff"}, {"#2a3646", "#e4e9f0"},
                 {"#2b3644", "#cfd6e0"}, {"#1d2631", "#e9edf2"}, {"#161d26", "#ffffff"}, {"#1b232e", "#f5f7fa"},
                 {"#202a36", "#eef2f6"}, {"#334052", "#c3ccd8"}, {"#3a4a5e", "#b6c0cd"}, {"#32425a", "#d7dee8"},
                 {"#5a6b82", "#8f9bab"}, {"#d8e0ec", "#1d2633"}, {"#a9b6c8", "#4a5668"}, {"#8a98ad", "#5d6b7e"},
                 {"#174a62", "#cdeaf7"}, {"#3fd3ff", "#0a8fc4"}, {"#1c2430", "#e9edf2"}, {"#c9d4e3", "#2c3a4d"},
                 {"#173a5e", "#dcecfb"}, {"#d8ecff", "#12385c"}, {"#3a3210", "#fff3c4"}, {"#ffe680", "#5a4300"},
                 {"#ecf1f8", "#1d2633"}, {"#9aa8bd", "#4a5668"}, {"#b26bff", "#7b3fe0"}, {"#c4cedc", "#3c4757"}})
            light.map.insert(a, b);
        v.push_back(light);
        v.push_back({"dracula", "Dracula", false, {}, fromRoles({
            "#1e1f29", "#252733", "#2b2d3a", "#3a3d4e", "#343746", "#232530", "#1c1d26", "#282a36", "#2d2f3d",
            "#44475a", "#55586e", "#4a4d62", "#7f8bbf", "#f8f8f2", "#c7c9d9", "#8f99c9", "#bd93f9", "#cfaeff",
            "#9568e0", "#6d4fb0", "#3f3560", "#ff79c6", "#3d3354", "#f3e8ff"})});
        v.push_back({"retro", "Retro console — green phosphor", false, "monospace", fromRoles({
            "#030803", "#071207", "#0a160a", "#103010", "#0f260f", "#061006", "#020602", "#050d05", "#081508",
            "#1a4a1f", "#21612a", "#164018", "#2e8a3a", "#4dff7a", "#35c95a", "#2a9e48", "#7dff9e", "#a6ffbe",
            "#2fb04c", "#1d6b2c", "#0f3d18", "#c8ff3d", "#0f3318", "#b8ffcb"})});
        v.push_back({"amber", "Amber terminal", false, "monospace", fromRoles({
            "#0a0600", "#140c02", "#180f03", "#2c1c06", "#261804", "#120b01", "#070400", "#0f0901", "#140c02",
            "#4a3008", "#5e3d0b", "#3e2807", "#946014", "#ffb340", "#d99530", "#a87424", "#ffcc66", "#ffd98a",
            "#c47f12", "#7a4d08", "#3d2604", "#ff8a3d", "#3a2506", "#ffe2b0"})});
        v.push_back({"nord", "Nord", false, {}, fromRoles({
            "#262b35", "#2b303b", "#333946", "#434c5e", "#3b4252", "#2a2f3a", "#242933", "#2e3440", "#323845",
            "#4c566a", "#56617a", "#4c566a", "#6f7c96", "#eceff4", "#d1d7e2", "#a3adc0", "#88c0d0", "#9fd0de",
            "#5e9fb3", "#5e81ac", "#36475d", "#b48ead", "#34465c", "#e5f0f5"})});
        v.push_back({"solarized", "Solarized dark", false, {}, fromRoles({
            "#00212b", "#04303c", "#073642", "#0b4554", "#0a3d4a", "#032a35", "#001e26", "#002b36", "#033340",
            "#13505f", "#1b6070", "#11505f", "#4f7480", "#eee8d5", "#b4bcb8", "#839496", "#2aa198", "#45bdb3",
            "#1d7f78", "#1f6f88", "#0d4a52", "#d33682", "#0d4458", "#d9f2f0"})});
        v.push_back({"synthwave", "Synthwave — neon night", false, {}, fromRoles({
            "#140b29", "#1c1038", "#22143f", "#33205c", "#2d1b50", "#190e33", "#0f0820", "#1a0f33", "#1f133b",
            "#3e2a6b", "#4d3584", "#432d74", "#7a5cb8", "#fbeaff", "#d5bff0", "#a98bd0", "#ff3fa4", "#ff6fbf",
            "#c41f7c", "#9a1f6e", "#4a1640", "#36f9f6", "#3a1850", "#ffe0f3"})});
        v.push_back({"gruvbox", "Gruvbox dark", false, {}, fromRoles({
            "#1d2021", "#262423", "#2e2b29", "#3c3836", "#36322f", "#242120", "#1a1c1d", "#282828", "#2c2a29",
            "#504945", "#5f5650", "#504945", "#7c6f64", "#ebdbb2", "#d5c4a1", "#a89984", "#8ec07c", "#a5d494",
            "#689d6a", "#427b58", "#2f3d2c", "#d3869b", "#3a3a28", "#f2e5bc"})});
        return v;
    }();
    return d;
}

static const Def* s_def = nullptr;  // running theme

static const Def& cur() {
    if (!s_def) s_def = &defs().front();
    return *s_def;
}

QList<QPair<QString, QString>> available() {
    QList<QPair<QString, QString>> out;
    for (const Def& d : defs()) out << qMakePair(d.key, d.label);
    return out;
}

bool isLight() { return cur().light; }
QString themeName() {
    const QString n = QSettings().value("ui/theme", "dark").toString();
    for (const Def& d : defs()) if (d.key == n) return n;
    return "dark";
}
void saveThemeName(const QString& name) { QSettings().setValue("ui/theme", name); }
QString runningName() { return cur().key; }

QString css(const QString& sheet) {
    const auto& m = cur().map;
    if (m.isEmpty()) return sheet;
    static const QRegularExpression re("#[0-9a-fA-F]{6}\\b");
    QString out;
    out.reserve(sheet.size());
    qsizetype last = 0;
    for (auto it = re.globalMatch(sheet); it.hasNext();) {
        const auto mt = it.next();
        out += QStringView(sheet).mid(last, mt.capturedStart() - last);
        const QString hex = mt.captured().toLower();
        out += m.value(hex, mt.captured());
        last = mt.capturedEnd();
    }
    out += QStringView(sheet).mid(last);
    return out;
}

QColor c(const char* sourceHex, int alpha) {
    QColor col(cur().map.value(QString::fromLatin1(sourceHex).toLower(), QString::fromLatin1(sourceHex)));
    col.setAlpha(alpha);
    return col;
}

QColor bg() { return isLight() ? QColor(0xee, 0xf1, 0xf5) : c("#1b232e"); }
QColor panel() { return isLight() ? QColor(0xf7, 0xf9, 0xfb) : c("#222c39"); }
QColor canvas() { return isLight() ? QColor(0xd9, 0xde, 0xe5) : c("#161d26"); }
QColor line() { return c("#334052"); }
QColor text() { return c("#d8e0ec"); }
QColor textDim() { return isLight() ? QColor(0x5d, 0x6b, 0x7e) : c("#8a98ad"); }
QColor accent() { return c("#3fd3ff"); }
QColor accent2() { return c("#b26bff"); }
QColor highlight() { return isLight() ? QColor(0x1f, 0x6f, 0x93) : c("#1f6f93"); }

// Tick / dot images for the coloured check boxes and radio buttons (drawn once, 1× and 2×).
static QString indicatorDir() {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/theme";
    QDir().mkpath(dir);
    auto save = [&](const QString& name, auto draw) {
        for (int k : {1, 2}) {
            QPixmap pm(16 * k, 16 * k);
            pm.fill(Qt::transparent);
            QPainter p(&pm);
            p.setRenderHint(QPainter::Antialiasing);
            p.scale(k, k);
            draw(p);
            p.end();
            pm.save(dir + "/" + name + (k == 2 ? "@2x.png" : ".png"));
        }
    };
    save("check", [](QPainter& p) {
        QPainterPath path;
        path.moveTo(3.6, 8.4);
        path.lineTo(6.6, 11.3);
        path.lineTo(12.5, 4.8);
        p.setPen(QPen(QColor(8, 22, 30), 3.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(path);
        p.setPen(QPen(Qt::white, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(path);
    });
    save("partial", [](QPainter& p) {
        p.setPen(QPen(Qt::white, 2.2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(4.5, 8), QPointF(11.5, 8));
    });
    save("dot", [](QPainter& p) {
        p.setPen(Qt::NoPen);
        p.setBrush(Qt::white);
        p.drawEllipse(QPointF(8, 8), 3.2, 3.2);
    });
    return dir;
}

void apply(QApplication& app) {
    const QString want = qEnvironmentVariableIsSet("BV_THEME") ? qEnvironmentVariable("BV_THEME") : themeName();  // BV_THEME: tests
    for (const Def& d : defs()) if (d.key == want) s_def = &d;
    app.setStyle(QStyleFactory::create("Fusion"));
    QPalette p;
    p.setColor(QPalette::Window, bg());
    p.setColor(QPalette::WindowText, text());
    p.setColor(QPalette::Base, isLight() ? QColor(Qt::white) : canvas());
    p.setColor(QPalette::AlternateBase, panel());
    p.setColor(QPalette::ToolTipBase, panel());
    p.setColor(QPalette::ToolTipText, text());
    p.setColor(QPalette::Text, text());
    p.setColor(QPalette::Button, panel());
    p.setColor(QPalette::ButtonText, text());
    p.setColor(QPalette::BrightText, Qt::white);
    p.setColor(QPalette::Highlight, highlight());
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Link, accent());
    p.setColor(QPalette::PlaceholderText, textDim());
    p.setColor(QPalette::Disabled, QPalette::Text, textDim());
    p.setColor(QPalette::Disabled, QPalette::ButtonText, textDim());
    p.setColor(QPalette::Disabled, QPalette::WindowText, textDim());
    app.setPalette(p);

    QFont f(cur().font.isEmpty() ? QString("Inter") : cur().font);
    if (cur().font == "monospace") { f = QFontDatabase::systemFont(QFontDatabase::FixedFont); f.setStyleHint(QFont::Monospace); }
    f.setPointSizeF(cur().font == "monospace" ? 9.0 : 9.5);
    app.setFont(f);

    const QString ind = indicatorDir();
    QString qss = R"(
        QMainWindow::separator { background: #2b3644; width: 3px; height: 3px; }
        QDockWidget { color: #d8e0ec; font-weight: 600; }
        QDockWidget::title { background: #1f2834; padding: 5px 8px; border-bottom: 1px solid #334052; }
        QMenuBar { background: #18202a; color: #d8e0ec; }
        QMenuBar::item:selected { background: #2a3646; }
        QMenu { background: #222c39; color: #d8e0ec; border: 1px solid #334052; }
        QMenu::item { padding: 5px 26px 5px 22px; }
        QMenu::item:selected { background: #1f6f93; }
        QMenu::separator { height: 1px; background: #334052; margin: 4px 8px; }
        QToolBar { background: #1d2631; border: none; border-bottom: 1px solid #2b3644; spacing: 2px; padding: 3px; }
        QToolButton { color: #d8e0ec; border: 1px solid transparent; border-radius: 5px; padding: 4px 7px; }
        QToolButton:hover { background: #2a3646; border-color: #3a4a5e; }
        QToolButton:checked { background: #174a62; border-color: #3fd3ff; }
        QTabWidget::pane { border: none; background: #161d26; }
        QTabBar::tab { background: #222c39; color: #a9b6c8; padding: 5px 12px; margin-right: 2px;
                       border-top-left-radius: 5px; border-top-right-radius: 5px; }
        QTabBar::tab:selected { background: #1f6f93; color: white; }
        QTabBar::tab:hover:!selected { background: #2a3646; }
        QPushButton { background: #2a3646; color: #d8e0ec; border: 1px solid #3a4a5e; border-radius: 5px; padding: 4px 10px; }
        QPushButton:hover { background: #32425a; }
        QPushButton:pressed { background: #1f6f93; }
        QPushButton:checked { background: #174a62; border-color: #3fd3ff; }
        QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox { background: #161d26; color: #d8e0ec; border: 1px solid #334052;
                       border-radius: 4px; padding: 2px 4px; selection-background-color: #1f6f93; }
        QComboBox QAbstractItemView { background: #222c39; color: #d8e0ec; selection-background-color: #1f6f93; }
        QTreeWidget, QListWidget { background: #1b232e; color: #d8e0ec; border: none; alternate-background-color: #202a36; }
        QHeaderView::section { background: #222c39; color: #8a98ad; border: none; padding: 4px; }
        QTreeWidget::item { padding: 2px; }
        QListWidget::item { border-radius: 6px; padding: 4px; }
        QListWidget::item:selected { background: #174a62; border: 1px solid #3fd3ff; }
        QScrollBar:vertical { background: #1b232e; width: 10px; }
        QScrollBar::handle:vertical { background: #334052; border-radius: 4px; min-height: 30px; }
        QScrollBar:horizontal { background: #1b232e; height: 10px; }
        QScrollBar::handle:horizontal { background: #334052; border-radius: 4px; min-width: 30px; }
        QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
        QSlider::groove:horizontal { height: 4px; background: #334052; border-radius: 2px; }
        QSlider::handle:horizontal { background: #3fd3ff; width: 12px; margin: -5px 0; border-radius: 6px; }
        QStatusBar { background: #18202a; color: #a9b6c8; }
        QCheckBox, QRadioButton { color: #d8e0ec; spacing: 7px; }
        QCheckBox::indicator, QGroupBox::indicator, QListView::indicator, QTreeView::indicator, QTableView::indicator {
                       width: 15px; height: 15px; border: 1.5px solid #5a6b82; border-radius: 4px; background: #161d26; }
        QCheckBox::indicator:hover, QGroupBox::indicator:hover, QListView::indicator:hover { border-color: #3fd3ff; }
        QCheckBox::indicator:checked, QGroupBox::indicator:checked, QListView::indicator:checked,
        QTreeView::indicator:checked, QTableView::indicator:checked {
                       border-color: #3fd3ff; image: url(IND/check.png);
                       background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #4fe0ff, stop:1 #1792c4); }
        QCheckBox::indicator:indeterminate, QListView::indicator:indeterminate, QTreeView::indicator:indeterminate {
                       border-color: #ffc233; image: url(IND/partial.png);
                       background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #ffd25e, stop:1 #d99a12); }
        QCheckBox::indicator:disabled, QListView::indicator:disabled { border-color: #334052; background: #1b232e; }
        QCheckBox::indicator:checked:disabled { background: #2b3a4c; border-color: #3a4a5e; }
        QRadioButton::indicator { width: 15px; height: 15px; border: 1.5px solid #5a6b82; border-radius: 9px; background: #161d26; }
        QRadioButton::indicator:hover { border-color: #3fd3ff; }
        QRadioButton::indicator:checked { border-color: #3fd3ff; image: url(IND/dot.png);
                       background: qradialgradient(cx:0.5, cy:0.5, radius:0.6, fx:0.4, fy:0.35, stop:0 #4fe0ff, stop:1 #1792c4); }
        QToolTip { background: #222c39; color: #d8e0ec; border: 1px solid #3a4a5e; }
        QToolButton#sectionHeader { color: #d8e0ec; font-weight: 600; text-align: left; border: none;
                       border-bottom: 1px solid #334052; border-radius: 0; padding: 6px 4px; background: #1f2834; }
    )";
    app.setStyleSheet(css(qss.replace("IND", ind)));
}

}  // namespace Theme

Section::Section(const QString& title, QWidget* content, QWidget* parent, bool expanded)
    : QWidget(parent), m_content(content) {
    m_header = new QToolButton(this);
    m_header->setObjectName("sectionHeader");
    m_header->setText(title);
    m_header->setCheckable(true);
    m_header->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_header->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto* l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(0);
    l->addWidget(m_header);
    l->addWidget(content);
    connect(m_header, &QToolButton::toggled, this, &Section::setExpanded);
    m_header->setChecked(expanded);
    setExpanded(expanded);
}

void Section::setExpanded(bool e) {
    m_header->setArrowType(e ? Qt::DownArrow : Qt::RightArrow);
    m_content->setVisible(e);
}

void Theme::makeColumnsResizable(QTableView* t) {
    auto* h = t->horizontalHeader();
    h->setSectionResizeMode(QHeaderView::Interactive);
    h->setStretchLastSection(true);
    h->setMinimumSectionSize(36);
    t->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    t->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    h->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(h, &QHeaderView::customContextMenuRequested, t, [t, h](const QPoint& pos) {
        QMenu m;
        m.addAction("Autofit columns", t, [t] { autofitColumns(t); });
        m.addAction("Stretch columns to width", t, [h] {
            h->setSectionResizeMode(QHeaderView::Stretch);
            h->setSectionResizeMode(QHeaderView::Interactive);  // keep them draggable
        });
        m.exec(h->mapToGlobal(pos));
    });
    t->setProperty("bvAutofit", true);
}

void Theme::autofitColumns(QTableView* t) {
    auto* h = t->horizontalHeader();
    const bool stretch = h->stretchLastSection();
    h->setStretchLastSection(false);
    t->resizeColumnsToContents();
    for (int c = 0; c < h->count(); ++c) h->resizeSection(c, h->sectionSize(c) + 12);  // breathing room
    h->setStretchLastSection(stretch);
}
