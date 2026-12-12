#include "ui/history_chart.h"

#include "core/metrics.h"

#include <QFont>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPen>
#include <QPointF>

#include <algorithm>
#include <limits>
#include <vector>

namespace tmog::ui {

HistoryChart::HistoryChart(Scale scale, QWidget *parent)
    : QWidget(parent)
    , m_scale(scale)
    , m_primaryColor(QColor("#69e06b"))
    , m_secondaryColor(QColor("#5b9dff"))
    , m_gridColor(QColor("#24303c"))
{
    setMinimumHeight(150);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void HistoryChart::setPrimary(const QVector<TimedSample> &values, const QColor &color)
{
    m_primary = values;
    m_primaryColor = color;
    recomputeMaximum();
    update();
}

void HistoryChart::setSecondary(const QVector<TimedSample> &values, const QColor &color)
{
    m_secondary = values;
    m_secondaryColor = color;
    recomputeMaximum();
    update();
}

void HistoryChart::setGridColor(const QColor &color)
{
    m_gridColor = color;
    update();
}

void HistoryChart::setWindowMs(qint64 windowMs)
{
    m_windowMs = qMax<qint64>(1000, windowMs);
    update();
}

void HistoryChart::setScale(Scale scale)
{
    if (m_scale == scale) {
        return;
    }
    m_scale = scale;
    recomputeMaximum();
    update();
}

QSize HistoryChart::sizeHint() const
{
    return {420, 170};
}

QSize HistoryChart::minimumSizeHint() const
{
    return {0, minimumHeight()};
}

void HistoryChart::recomputeMaximum()
{
    if (m_scale == Scale::Percent) {
        m_maximum = 100.0;
        return;
    }

    double maximum = 0.0;
    for (const TimedSample &sample : m_primary) {
        maximum = std::max(maximum, sample.value);
    }
    for (const TimedSample &sample : m_secondary) {
        maximum = std::max(maximum, sample.value);
    }
    m_maximum = std::max(1.0, maximum * 1.15);
}

namespace {

QString axisLabel(HistoryChart::Scale scale, double value)
{
    switch (scale) {
    case HistoryChart::Scale::Percent:
        return QStringLiteral("%1%").arg(qRound(value));
    case HistoryChart::Scale::Ratio:
        return formatRatio(value);
    case HistoryChart::Scale::Temperature:
        return formatTemp(value);
    case HistoryChart::Scale::Watts:
        return formatWatts(value);
    case HistoryChart::Scale::Frequency:
        return formatMHz(value);
    case HistoryChart::Scale::Rate:
        return formatRate(value);
    }
    return formatRate(value);
}

// Breaks a run when the gap exceeds 3x the series' own median interval, so
// fast and slow series each draw honest gaps without configured cadences.
qint64 gapThreshold(const QVector<TimedSample> &series)
{
    std::vector<qint64> dts;
    for (int i = 1; i < series.size(); ++i) {
        const qint64 dt = series.at(i).ms - series.at(i - 1).ms;
        if (dt > 0) {
            dts.push_back(dt);
        }
    }
    if (dts.size() < 2) {
        return std::numeric_limits<qint64>::max();
    }
    std::nth_element(dts.begin(), dts.begin() + static_cast<ptrdiff_t>(dts.size() / 2), dts.end());
    return dts[dts.size() / 2] * 3;
}

} // namespace

void HistoryChart::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    QFont axisFont = font();
    axisFont.setPixelSize(10);
    painter.setFont(axisFont);

    const int leftGutter = m_scale == Scale::Percent     ? 34
        : m_scale == Scale::Ratio                        ? 44
        : m_scale == Scale::Temperature || m_scale == Scale::Watts
                || m_scale == Scale::Frequency
            ? 52
            : 58;
    const QRectF plot = QRectF(rect()).adjusted(leftGutter, 10, -10, -8);
    if (plot.width() <= 4.0 || plot.height() <= 4.0) {
        return;
    }

    const QColor labelColor = palette().color(QPalette::PlaceholderText);
    QColor grid = m_gridColor;
    grid.setAlpha(120);

    // Keep axis labels from overlapping when the plot is short.
    const int divisions = qBound(1, static_cast<int>(plot.height() / 26.0), 4);
    painter.setPen(QPen(grid, 1.0));
    for (int index = 0; index <= divisions; ++index) {
        const double fraction = static_cast<double>(index) / divisions;
        const double y = plot.bottom() - fraction * plot.height();
        painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));

        painter.setPen(labelColor);
        painter.drawText(QRectF(0, y - 8, leftGutter - 7, 16),
                         Qt::AlignRight | Qt::AlignVCenter,
                         axisLabel(m_scale, fraction * m_maximum));
        painter.setPen(QPen(grid, 1.0));
    }

    if (m_primary.isEmpty() && m_secondary.isEmpty()) {
        painter.setPen(labelColor);
        painter.drawText(plot, Qt::AlignCenter, QStringLiteral("Waiting for samples"));
        return;
    }

    qint64 newest = 0;
    for (const TimedSample &sample : m_primary) {
        newest = std::max(newest, sample.ms);
    }
    for (const TimedSample &sample : m_secondary) {
        newest = std::max(newest, sample.ms);
    }
    const qint64 oldest = newest - m_windowMs;
    const auto xOf = [&](qint64 ms) {
        const double fraction = m_windowMs > 0
            ? static_cast<double>(ms - oldest) / static_cast<double>(m_windowMs)
            : 1.0;
        return plot.left() + std::clamp(fraction, 0.0, 1.0) * plot.width();
    };

    const auto drawSeries = [&](const QVector<TimedSample> &series,
                                const QColor &color,
                                bool fill,
                                bool drawLatestDot) {
        const qint64 threshold = gapThreshold(series);
        QVector<QPointF> run;
        run.reserve(series.size());
        QPointF lastPoint;
        bool hasLastPoint = false;
        qint64 previousMs = 0;
        bool hasPrevious = false;

        const auto flush = [&]() {
            if (run.isEmpty()) {
                return;
            }
            if (run.size() >= 2) {
                QPainterPath path(run.first());
                for (int index = 1; index < run.size(); ++index) {
                    path.lineTo(run.at(index));
                }
                if (fill) {
                    QPainterPath area = path;
                    area.lineTo(run.last().x(), plot.bottom());
                    area.lineTo(run.first().x(), plot.bottom());
                    area.closeSubpath();
                    QColor fillColor = color;
                    fillColor.setAlpha(30);
                    painter.fillPath(area, fillColor);
                }
                painter.setBrush(Qt::NoBrush);
                QColor halo = color;
                halo.setAlpha(26);
                painter.setPen(QPen(halo, 7.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                painter.drawPath(path);
                QColor mid = color;
                mid.setAlpha(70);
                painter.setPen(QPen(mid, 3.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                painter.drawPath(path);
                painter.setPen(QPen(color, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                painter.drawPath(path);
            } else {
                painter.setPen(Qt::NoPen);
                painter.setBrush(color);
                painter.drawEllipse(run.first(), 2.6, 2.6);
            }
            run.clear();
        };

        for (const TimedSample &sample : series) {
            if (sample.ms < oldest) {
                continue;
            }
            if (hasPrevious && sample.ms - previousMs > threshold) {
                flush();
            }
            const double value = std::clamp(sample.value, 0.0, m_maximum);
            const QPointF point(xOf(sample.ms), plot.bottom() - (value / m_maximum) * plot.height());
            run.append(point);
            lastPoint = point;
            hasLastPoint = true;
            previousMs = sample.ms;
            hasPrevious = true;
        }
        flush();

        if (drawLatestDot && hasLastPoint) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(color);
            painter.drawEllipse(lastPoint, 2.6, 2.6);
        }
    };

    drawSeries(m_primary, m_primaryColor, m_secondary.isEmpty(), true);
    if (!m_secondary.isEmpty()) {
        drawSeries(m_secondary, m_secondaryColor, false, true);
    }
}

} // namespace tmog
