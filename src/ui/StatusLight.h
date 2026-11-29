#pragma once
#include <QIcon>
#include <QVariantAnimation>
#include <QWidget>

// A glowing "LED" pill: green = success, amber = partial, red = failed, grey = idle.
class StatusLight : public QWidget {
    Q_OBJECT
public:
    enum State { Idle, Bad, Partial, Good };
    explicit StatusLight(QWidget* parent = nullptr);
    void setState(State s, const QString& title, const QString& detail = QString());
    State state() const { return m_state; }
    static QColor color(State s);
    static QIcon ledIcon(State s);  // small LED for tab bars
    QSize sizeHint() const override { return {320, 46}; }
    QSize minimumSizeHint() const override { return {200, 46}; }
signals:
    void stateChanged(StatusLight::State s);
protected:
    void paintEvent(QPaintEvent*) override;
private:
    State m_state = Idle;
    QString m_title, m_detail;
    QVariantAnimation m_flash;  // brief glow burst when the state changes
};
