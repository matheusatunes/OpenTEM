#pragma once
#include <QFutureWatcher>
#include <QWidget>

class QListWidget;
class QListWidgetItem;
class QTreeWidget;
class QTreeWidgetItem;
class QLabel;
class QLineEdit;
class QFileInfo;
class QStackedWidget;
class QToolButton;
class QButtonGroup;

// Experiments panel: the data files of a folder, shown as
//   Icons — thumbnail grid (the thumbnails stored in the files),
//   List  — one row per file with a small thumbnail, type, size and date,
//   Tree  — the folder and its sub-folders as a file tree (sub-folders load when expanded).
// The view is remembered ("experiments/view").
class ExperimentsPanel : public QWidget {
    Q_OBJECT
public:
    enum View { Icons = 0, List = 1, Tree = 2 };
    explicit ExperimentsPanel(QWidget* parent = nullptr);
    void setFolder(const QString& dir);  // list every data file of a folder
    void addFile(const QString& path);   // list just this file (single-file open)
    QString folder() const { return m_dir; }  // last folder used (dialog start dir)
    void selectFile(const QString& path);
    void setView(int v);
    int view() const { return m_view; }

signals:
    void openRequested(const QString& path);
    void chooseFolderRequested();

private:
    void loadThumbs();
    void addItem(const QFileInfo& fi);
    void loadThumb(const QString& path, int gen);
    void applyListView();
    void fillTreeChildren(QTreeWidgetItem* parent, const QString& dir);
    void rebuildTree();
    void applyFilter();
    QString m_dir;
    bool m_folderMode = false;  // a whole folder is listed (vs. individually opened files)
    QStringList m_files;        // files listed (absolute paths), in order
    QListWidget* m_list = nullptr;
    QTreeWidget* m_tree = nullptr;
    QStackedWidget* m_stack = nullptr;
    QButtonGroup* m_viewGroup = nullptr;
    QToolButton* m_up = nullptr;
    QLabel* m_folderLabel = nullptr;
    QLineEdit* m_filter = nullptr;
    QHash<QString, QPixmap> m_thumbs;  // path → loaded thumbnail
    int m_view = Icons;
    int m_generation = 0;
};
