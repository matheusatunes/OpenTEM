#pragma once
// Images open in other tabs, offered as the content of the second half of a split view (side view of an image tab,
// EELS "Two maps", EDX "Two views"). MainWindow installs the provider; tabs ask it when their list opens.
#include "core/ImageData.h"
#include "io/Export.h"
#include <QComboBox>
#include <QPointer>
#include <functional>

struct ExtSource {
    QString title;                          // "A: BF" or "file › A: BF" (other experiment)
    std::function<ImagePtr()> image;        // current image of that tab (live for image tabs)
    std::function<DisplayParams()> display; // its contrast / colour map
    QPointer<QObject> live;                 // image tab: emits imageReplaced() on a new frame / recompute
};
using ExtSourceProvider = std::function<QList<ExtSource>(const QWidget* exclude)>;
inline ExtSourceProvider& extSourceProvider() {
    static ExtSourceProvider p;
    return p;
}
inline QList<ExtSource> extSources(const QWidget* exclude) {
    return extSourceProvider() ? extSourceProvider()(exclude) : QList<ExtSource>{};
}

// Combo box that refreshes its items just before the list opens (open tabs change all the time).
class PopupCombo : public QComboBox {
public:
    using QComboBox::QComboBox;
    std::function<void()> beforePopup;
    void showPopup() override {
        if (beforePopup) beforePopup();
        QComboBox::showPopup();
    }
};
