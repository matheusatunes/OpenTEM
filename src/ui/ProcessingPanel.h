#pragma once
#include "core/ImageData.h"
#include <QRect>
#include <QVariantMap>
#include <QWidget>
#include <functional>

// ---- registry of processing operations ------------------------------------
namespace Ops {
struct Param {
    QString key, label;
    enum Type { Double, Int, Bool, Choice } type = Double;
    double min = 0, max = 1, def = 0, step = 0.1;
    int decimals = 2;
    QString suffix;
    QStringList choices;  // Choice: drop-down entries (value = index)
};
struct Def {
    QString id, name, menu;     // menu: "Filters", "FFT", "Geometry", "Math", "Complex"
    QList<Param> params;
    bool usesRoi = false;       // FFT of ROI; crop
    bool needsRoi = false;      // crop requires a ROI
    QString shortcut;
    std::function<ImagePtr(const ImageData&, const QVariantMap&, const QRect&)> run;
};
const QList<Def>& all();
const Def* find(const QString& id);
QVariantMap defaults(const Def& d);
QString describe(const Def& d, const QVariantMap& p);
}

// ---- Processing Settings side panel: edit the parameters of a derived image
class QFormLayout;
class QLabel;

class ProcessingPanel : public QWidget {
    Q_OBJECT
public:
    explicit ProcessingPanel(QWidget* parent = nullptr);
    // Show controls for the given op (nullptr = nothing selected).
    void showOp(const Ops::Def* def, const QVariantMap& params, const QString& sourceTitle);
signals:
    void paramsChanged(const QVariantMap& params);
private:
    QFormLayout* m_form;
    QLabel* m_title;
    QWidget* m_body;
    QVariantMap m_params;
};
