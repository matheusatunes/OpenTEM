#include "ExperimentsPanel.h"
#include "Theme.h"
#include "io/VeloxEmd.h"
#include "io/GatanDM.h"
#include "core/FourD.h"
#include <algorithm>
#include <QButtonGroup>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <functional>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>
#include <QThreadPool>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrent>

static const QStringList& dataPatterns() {
    static const QStringList p = {"*.emd", "*.EMD", "*.dm3", "*.DM3", "*.dm4", "*.DM4", "*.blo", "*.BLO", "*.mib", "*.MIB", "*_master.h5"};
    return p;
}

static QFileInfoList dataFiles(const QString& dir) {
    QFileInfoList files = QDir(dir).entryInfoList(dataPatterns(), QDir::Files, QDir::Time | QDir::Reversed);
    files.erase(std::remove_if(files.begin(), files.end(), [](const QFileInfo& fi) { return fi.fileName().startsWith("._"); }), files.end());  // macOS sidecars
    return files;
}

static QString typeOf(const QFileInfo& fi) {
    const QString s = fi.suffix().toLower();
    if (s == "emd") return "EMD";
    if (s == "dm3" || s == "dm4") return s.toUpper();
    if (s == "blo") return "4D · BLO";
    if (s == "mib") return "4D · MIB";
    if (s == "h5") return "4D · ARINA";
    return s.toUpper();
}

static QString sizeOf(qint64 bytes) {
    const double mb = bytes / 1048576.0;
    return mb > 1024 ? QString("%1 GB").arg(mb / 1024, 0, 'f', 2) : QString("%1 MB").arg(mb, 0, 'f', 1);
}

static QPixmap placeholder(int n = 112) {
    QPixmap pm(n, n);
    pm.fill(Theme::canvas());
    QPainter p(&pm);
    p.setPen(Theme::line());
    p.drawRect(0, 0, n - 1, n - 1);
    return pm;
}

// Thumbnails keep their colours when selected (no highlight tint).
static QIcon thumbIcon(const QPixmap& pm) {
    QIcon i(pm);
    i.addPixmap(pm, QIcon::Selected);
    return i;
}

static QPixmap square(const QPixmap& src, int n) {
    QPixmap pm(n, n);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    const QPixmap s = src.scaled(n, n, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    p.drawPixmap((n - s.width()) / 2, (n - s.height()) / 2, s);
    return pm;
}

// Little glyphs for the view switch and the tree's folders.
static QIcon viewIcon(int kind) {
    QPixmap pm(36, 36);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor ink = Theme::text();
    p.setPen(Qt::NoPen);
    p.setBrush(ink);
    if (kind == 0) {  // icons: 2 × 2 tiles
        for (int i = 0; i < 2; ++i)
            for (int j = 0; j < 2; ++j) p.drawRoundedRect(QRectF(6 + i * 13, 6 + j * 13, 11, 11), 2, 2);
    } else if (kind == 1) {  // list: thumbnail + line, three rows
        for (int j = 0; j < 3; ++j) {
            p.drawRoundedRect(QRectF(5, 6 + j * 9, 7, 7), 1.5, 1.5);
            p.drawRoundedRect(QRectF(15, 8 + j * 9, 16, 3), 1.5, 1.5);
        }
    } else if (kind == 2) {  // tree: branches
        p.setPen(QPen(ink, 2.2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(9, 8, 9, 28);
        p.drawLine(9, 18, 17, 18);
        p.drawLine(9, 28, 17, 28);
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(QRectF(5, 4, 9, 7), 1.5, 1.5);
        p.drawRoundedRect(QRectF(18, 15, 13, 6), 1.5, 1.5);
        p.drawRoundedRect(QRectF(18, 25, 13, 6), 1.5, 1.5);
    } else if (kind == 3) {  // folder
        QPainterPath path;
        path.moveTo(4, 10); path.lineTo(14, 10); path.lineTo(17, 13); path.lineTo(32, 13);
        path.lineTo(32, 29); path.lineTo(4, 29); path.closeSubpath();
        p.setPen(QPen(ink, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Theme::c("#3fd3ff", 70));
        p.drawPath(path);
    } else if (kind == 4) {  // up
        p.setPen(QPen(ink, 2.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(18, 29, 18, 8);
        p.drawLine(18, 8, 10, 16);
        p.drawLine(18, 8, 26, 16);
    }
    return QIcon(pm);
}

ExperimentsPanel::ExperimentsPanel(QWidget* parent) : QWidget(parent) {
    auto* open = new QPushButton("Open folder…");
    m_up = new QToolButton;
    m_up->setIcon(viewIcon(4));
    m_up->setToolTip("Parent folder");
    m_up->setAutoRaise(true);
    m_viewGroup = new QButtonGroup(this);
    m_viewGroup->setExclusive(true);
    auto* top = new QHBoxLayout;
    top->setContentsMargins(0, 0, 0, 0);
    top->setSpacing(2);
    top->addWidget(open, 1);
    top->addWidget(m_up);
    const char* tips[] = {"Icons — thumbnail grid", "List — thumbnail, type, size and date", "Tree — folder and sub-folders"};
    for (int k = 0; k < 3; ++k) {
        auto* b = new QToolButton;
        b->setIcon(viewIcon(k));
        b->setIconSize(QSize(18, 18));
        b->setCheckable(true);
        b->setAutoRaise(true);
        b->setToolTip(tips[k]);
        m_viewGroup->addButton(b, k);
        top->addWidget(b);
    }
    m_filter = new QLineEdit;
    m_filter->setPlaceholderText("Filter (e.g. SI, DPC, 48000)");
    m_filter->setClearButtonEnabled(true);
    m_folderLabel = new QLabel;
    m_folderLabel->setWordWrap(true);
    m_folderLabel->setStyleSheet(Theme::css("color:#8a98ad; font-size: 8.5pt;"));
    m_list = new QListWidget;
    m_list->setMovement(QListView::Static);
    m_list->setWordWrap(true);
    m_list->setResizeMode(QListView::Adjust);
    m_tree = new QTreeWidget;
    m_tree->setColumnCount(2);
    m_tree->setHeaderLabels({"Name", "Size"});
    m_tree->setIconSize(QSize(28, 28));
    m_tree->setIndentation(14);
    m_tree->setUniformRowHeights(true);
    m_tree->header()->setStretchLastSection(false);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_stack = new QStackedWidget;
    m_stack->addWidget(m_list);
    m_stack->addWidget(m_tree);
    auto* l = new QVBoxLayout(this);
    l->setContentsMargins(6, 6, 6, 6);
    l->addLayout(top);
    l->addWidget(m_folderLabel);
    l->addWidget(m_filter);
    l->addWidget(m_stack, 1);
    connect(open, &QPushButton::clicked, this, &ExperimentsPanel::chooseFolderRequested);
    connect(m_up, &QToolButton::clicked, this, [this] {
        QDir d(m_dir);
        if (!m_dir.isEmpty() && d.cdUp()) setFolder(d.absolutePath());
    });
    auto openItem = [this](QListWidgetItem* it) { emit openRequested(it->data(Qt::UserRole).toString()); };
    connect(m_list, &QListWidget::itemActivated, this, openItem);
    connect(m_list, &QListWidget::itemClicked, this, openItem);
    auto openTree = [this](QTreeWidgetItem* it) {
        const QString p = it->data(0, Qt::UserRole).toString();
        if (!p.isEmpty() && !it->data(0, Qt::UserRole + 1).toBool()) emit openRequested(p);  // files only
    };
    connect(m_tree, &QTreeWidget::itemClicked, this, openTree);
    connect(m_tree, &QTreeWidget::itemActivated, this, openTree);
    connect(m_tree, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* it) {
        if (it->data(0, Qt::UserRole + 2).toBool()) return;  // already filled
        it->setData(0, Qt::UserRole + 2, true);
        fillTreeChildren(it, it->data(0, Qt::UserRole).toString());
        applyFilter();
    });
    connect(m_viewGroup, &QButtonGroup::idClicked, this, [this](int id) { setView(id); });
    connect(m_filter, &QLineEdit::textChanged, this, [this] { applyFilter(); });
    m_view = std::clamp(QSettings().value("experiments/view", int(Icons)).toInt(), 0, 2);
    m_viewGroup->button(m_view)->setChecked(true);
    setView(m_view);
}

void ExperimentsPanel::setView(int v) {
    m_view = std::clamp(v, 0, 2);
    QSettings().setValue("experiments/view", m_view);
    if (auto* b = m_viewGroup->button(m_view); b && !b->isChecked()) b->setChecked(true);
    m_up->setVisible(m_view == Tree && m_folderMode);
    if (m_view == Tree) {
        rebuildTree();
        m_stack->setCurrentWidget(m_tree);
    } else {
        applyListView();
        m_stack->setCurrentWidget(m_list);
    }
}

void ExperimentsPanel::applyListView() {
    const bool icons = m_view == Icons;
    m_list->setViewMode(icons ? QListView::IconMode : QListView::ListMode);
    m_list->setIconSize(icons ? QSize(100, 100) : QSize(44, 44));
    m_list->setGridSize(icons ? QSize(116, 140) : QSize());
    m_list->setUniformItemSizes(icons);
    m_list->setSpacing(icons ? 4 : 1);
    m_list->setWordWrap(icons);
    m_list->setMovement(QListView::Static);
    for (int i = 0; i < m_list->count(); ++i) {
        auto* it = m_list->item(i);
        const QString name = it->data(Qt::UserRole + 1).toString();
        it->setText(icons ? name : name + "\n" + it->data(Qt::UserRole + 2).toString());
        it->setTextAlignment(icons ? Qt::AlignHCenter | Qt::AlignTop : Qt::AlignLeft | Qt::AlignVCenter);
    }
}

void ExperimentsPanel::fillTreeChildren(QTreeWidgetItem* parent, const QString& dir) {
    const QFileInfoList subs = QDir(dir).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase);
    for (const QFileInfo& d : subs) {
        if (d.fileName().startsWith('.')) continue;
        auto* it = new QTreeWidgetItem({d.fileName()});
        it->setIcon(0, viewIcon(3));
        it->setData(0, Qt::UserRole, d.absoluteFilePath());
        it->setData(0, Qt::UserRole + 1, true);  // folder
        it->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
        it->setToolTip(0, d.absoluteFilePath());
        parent ? parent->addChild(it) : m_tree->addTopLevelItem(it);
    }
    for (const QFileInfo& fi : dataFiles(dir)) {
        const QString path = fi.absoluteFilePath();
        auto* it = new QTreeWidgetItem({fi.completeBaseName(), sizeOf(fi.size())});
        it->setData(0, Qt::UserRole, path);
        it->setIcon(0, thumbIcon(m_thumbs.contains(path) ? square(m_thumbs[path], 28) : placeholder(28)));
        it->setToolTip(0, QString("%1\n%2 · %3 · %4").arg(path, typeOf(fi), sizeOf(fi.size()), fi.lastModified().toString("yyyy-MM-dd HH:mm")));
        it->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        parent ? parent->addChild(it) : m_tree->addTopLevelItem(it);
        if (!m_thumbs.contains(path) && !m_files.contains(path)) loadThumb(path, m_generation);  // top-level files load with the list
    }
    if (parent && parent->childCount() == 0) parent->setChildIndicatorPolicy(QTreeWidgetItem::DontShowIndicator);
}

void ExperimentsPanel::rebuildTree() {
    m_tree->clear();
    if (m_folderMode) {
        fillTreeChildren(nullptr, m_dir);
    } else {
        for (const QString& path : m_files) {  // individually opened files: flat list
            const QFileInfo fi(path);
            auto* it = new QTreeWidgetItem({fi.completeBaseName(), sizeOf(fi.size())});
            it->setData(0, Qt::UserRole, path);
            it->setIcon(0, thumbIcon(m_thumbs.contains(path) ? square(m_thumbs[path], 28) : placeholder(28)));
            it->setToolTip(0, path);
            it->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
            m_tree->addTopLevelItem(it);
        }
    }
    applyFilter();
}

void ExperimentsPanel::applyFilter() {
    const QString t = m_filter->text();
    auto match = [&t](const QString& path) { return t.isEmpty() || path.section('/', -1).contains(t, Qt::CaseInsensitive); };
    for (int i = 0; i < m_list->count(); ++i) m_list->item(i)->setHidden(!match(m_list->item(i)->data(Qt::UserRole).toString()));
    std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* it) {
        if (it->data(0, Qt::UserRole + 1).toBool()) {
            for (int k = 0; k < it->childCount(); ++k) walk(it->child(k));
        } else {
            it->setHidden(!match(it->data(0, Qt::UserRole).toString()));
        }
    };
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) walk(m_tree->topLevelItem(i));
}

void ExperimentsPanel::setFolder(const QString& dir) {
    m_dir = dir;
    m_folderMode = true;
    m_folderLabel->setText(QDir(dir).dirName());
    m_folderLabel->setToolTip(dir);
    ++m_generation;
    m_list->clear();
    m_files.clear();
    for (const QFileInfo& fi : dataFiles(dir)) addItem(fi);
    loadThumbs();
    setView(m_view);
}

void ExperimentsPanel::addFile(const QString& path) {
    QFileInfo fi(path);
    // Already showing this file's folder: nothing to add (it is listed there).
    if (m_folderMode && QFileInfo(m_dir) == QFileInfo(fi.absolutePath())) return;
    m_dir = fi.absolutePath();
    if (m_folderMode) {
        m_folderMode = false;
        ++m_generation;  // drop thumbnails still loading for the old folder
        m_list->clear();
        m_files.clear();
    }
    m_folderLabel->setText("Opened files");
    m_folderLabel->setToolTip(QString());
    if (m_files.contains(fi.absoluteFilePath())) return;
    addItem(fi);
    loadThumb(fi.absoluteFilePath(), m_generation);
    setView(m_view);
}

void ExperimentsPanel::addItem(const QFileInfo& fi) {
    const QString path = fi.absoluteFilePath();
    auto* it = new QListWidgetItem(thumbIcon(m_thumbs.contains(path) ? m_thumbs[path] : placeholder()), fi.completeBaseName());
    it->setData(Qt::UserRole, path);
    it->setData(Qt::UserRole + 1, fi.completeBaseName());
    it->setData(Qt::UserRole + 2, QString("%1 · %2 · %3").arg(typeOf(fi), sizeOf(fi.size()), fi.lastModified().toString("yyyy-MM-dd HH:mm")));
    it->setToolTip(QString("%1\n%2").arg(path, sizeOf(fi.size())));
    m_list->addItem(it);
    m_files << path;
}

void ExperimentsPanel::selectFile(const QString& path) {
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->data(Qt::UserRole).toString() == path) {
            QSignalBlocker b(m_list);
            m_list->setCurrentRow(i);
            break;
        }
    QSignalBlocker b(m_tree);
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
        if ((*it)->data(0, Qt::UserRole).toString() == path) { m_tree->setCurrentItem(*it); break; }
}

void ExperimentsPanel::loadThumbs() {
    const int gen = m_generation;
    for (const QString& f : m_files)
        if (!m_thumbs.contains(f)) loadThumb(f, gen);
}

void ExperimentsPanel::loadThumb(const QString& path, int gen) {
    auto* watcher = new QFutureWatcher<QImage>(this);
    connect(watcher, &QFutureWatcher<QImage>::finished, this, [this, watcher, path, gen] {
        watcher->deleteLater();
        if (gen != m_generation) return;
        QImage img = watcher->result();
        if (img.isNull()) return;
        const QPixmap pm = QPixmap::fromImage(img.scaled(112, 112, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        if (m_thumbs.size() > 4000) m_thumbs.clear();
        m_thumbs.insert(path, pm);
        for (int k = 0; k < m_list->count(); ++k)
            if (m_list->item(k)->data(Qt::UserRole).toString() == path) m_list->item(k)->setIcon(thumbIcon(pm));
        for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
            if ((*it)->data(0, Qt::UserRole).toString() == path) (*it)->setIcon(0, thumbIcon(square(pm, 28)));
    });
    watcher->setFuture(QtConcurrent::run([path] {
        if (FourD::Dataset::isFourDFile(path)) return FourD::readThumbnail(path);
        return GatanDM::isDmFile(path) ? GatanDM::readThumbnail(path) : VeloxEmd::readThumbnail(path);
    }));
}
