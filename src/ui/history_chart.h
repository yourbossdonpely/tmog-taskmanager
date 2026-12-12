#pragma once

#include "core/metrics.h"

#include <QColor>
#include <QVector>
#include <QWidget>

namespace tmog::ui {

struct TimedSample
{
    qint64 ms = 0;
    double value = 0.0;
};

// Appends reading.value at nowMs when Available (anything else records a gap
// by its absence) and drops samples older than the window. Pure; unit-tested.
inline void appendTimedSample(QVector<TimedSample> &history,
                              qint64 nowMs,
                              const Reading &reading,
                              qint64 windowMs = 60000)
{
    if (reading.hasValue()) {
        history.append(TimedSample{nowMs, reading.value});
    }
    while (!history.isEmpty() && history.first().ms < nowMs - windowMs) {
        history.removeFirst();
    }
}

class HistoryChart : public QWidget
{
    Q_OBJECT

public:
    enum class Scale {
        Percent,
        Rate,
        Ratio,
        Temperature,
        Watts,
        Frequency,
    };

    explicit HistoryChart(Scale scale, QWidget *parent = nullptr);

    void setPrimary(const QVector<TimedSample> &values, const QColor &color);
    void setSecondary(const QVector<TimedSample> &values, const QColor &color);
    void setGridColor(const QColor &color);
    void setWindowMs(qint64 windowMs);
    void setScale(Scale scale);

    QSize sizeHint() const override;
    // The explicit minimumHeight set by callers is the layout floor; the
    // default minimumSizeHint would re-expand to the 170px sizeHint and
    // silently override narrower requests.
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void recomputeMaximum();

    Scale m_scale;
    QVector<TimedSample> m_primary;
    QVector<TimedSample> m_secondary;
    QColor m_primaryColor;
    QColor m_secondaryColor;
    QColor m_gridColor;
    qint64 m_windowMs = 60000;
    double m_maximum = 100.0;
};

} // namespace tmog
