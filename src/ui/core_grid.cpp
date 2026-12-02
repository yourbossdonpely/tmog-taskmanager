#include "ui/core_grid.h"

#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <limits>

namespace tmog::ui {

namespace {

constexpr int kCellHeight = 46;
constexpr int kCellGap = 8;
constexpr int kSparkHeight = 15;

double gap()
{
    return std::numeric_limits<double>::quiet_NaN();
}

QColor withAlpha(QColor color, double alpha)
{
    color.setAlphaF(alpha);
    return color;
}

} // namespace

CoreGrid::CoreGrid(QWidget *parent)
    : QWidget(parent)
    , m_theme(themeById(QStringLiteral("dark")))
{
    setMinimumHeight(kCellHeight);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
}

void CoreGrid::setTheme(const ThemeTokens &theme)
{
    m_theme = theme;
    update();
}

void CoreGrid::setCores(const QVector<CoreLoad> &cores, const ThemeTokens &theme)
{
    m_theme = theme;
    if (m_tracks.size() != cores.size()) {
        m_tracks.resize(cores.size());
    }
    for (int index = 0; index < cores.size(); ++index) {
        const CoreLoad &core = cores.at(index);
        Track &track = m_tracks[index];
        track.label = core.label;
        track.available = core.percent.hasValue();
        track.detail = core.percent.detail;
        track.latest = track.available ? std::optional<double>(core.percent.value)
                                       : std::nullopt;
        track.history.append(track.available ? core.percent.value : gap());
        if (track.history.size() > kHistoryLimit) {
            track.history.remove(0, track.history.size() - kHistoryLimit);
        }
    }
    const int rows = m_tracks.isEmpty()
        ? 1
        : (m_tracks.size() + kColumns - 1) / kColumns;
    setMinimumHeight(rows * kCellHeight + (rows - 1) * kCellGap);
    update();
}

QSize CoreGrid::sizeHint() const
{
    const int rows = m_tracks.isEmpty() ? 1 : (m_tracks.size() + kColumns - 1) / kColumns;
    return QSize(560, rows * kCellHeight + (rows - 1) * kCellGap);
}

void CoreGrid::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    if (m_tracks.isEmpty()) {
        painter.setPen(m_theme.textMuted);
        painter.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter,
                         QStringLiteral("Per-core utilization is not available on this system."));
        return;
    }

    const int columns = std::min<int>(kColumns, m_tracks.size());
    const double cellWidth =
        (width() - (columns - 1) * kCellGap) / static_cast<double>(columns);

    QFont labelFont = font();
    labelFont.setPointSizeF(qMax(7.0, font().pointSizeF() - 2.0));
    QFont valueFont = labelFont;
    valueFont.setBold(true);
    const QFontMetrics labelMetrics(labelFont);

    for (int index = 0; index < m_tracks.size(); ++index) {
        const Track &track = m_tracks.at(index);
        const int column = index % columns;
        const int row = index / columns;
        const QRectF cell(column * (cellWidth + kCellGap),
                          row * (kCellHeight + kCellGap),
                          cellWidth,
                          kCellHeight);

        painter.setPen(Qt::NoPen);
        painter.setBrush(withAlpha(m_theme.panelRaised, m_theme.dark ? 0.5 : 0.65));
        painter.drawRoundedRect(cell, 7, 7);

        const QColor accent = track.available ? m_theme.cpu : m_theme.textMuted;
        const QString value = track.latest.has_value()
            ? QStringLiteral("%1%").arg(*track.latest, 0, 'f', 0)
            : QStringLiteral("—");

        painter.setFont(labelFont);
        painter.setPen(m_theme.textMuted);
        painter.drawText(cell.adjusted(9, 4, -9, 0),
                         Qt::AlignLeft | Qt::AlignTop,
                         labelMetrics.elidedText(track.label, Qt::ElideRight,
                                                 qMax(24, static_cast<int>(cellWidth) - 44)));

        painter.setFont(valueFont);
        painter.setPen(accent);
        painter.drawText(cell.adjusted(9, 4, -9, 0), Qt::AlignRight | Qt::AlignTop, value);

        // Sparkline: the recent history for this core, gaps left blank.
        const QRectF spark(cell.left() + 9,
                           cell.bottom() - kSparkHeight - 7,
                           cell.width() - 18,
                           kSparkHeight);
        if (spark.width() > 4) {
            painter.setPen(QPen(withAlpha(accent, 0.9), 1.4));
            QPainterPath path;
            bool started = false;
            const double step = track.history.size() > 1
                ? spark.width() / static_cast<double>(track.history.size() - 1)
                : 0.0;
            for (int sample = 0; sample < track.history.size(); ++sample) {
                const double valueSample = track.history.at(sample);
                if (std::isnan(valueSample)) {
                    started = false;
                    continue;
                }
                const double x = spark.left() + sample * step;
                const double y = spark.bottom()
                    - qBound(0.0, valueSample, 100.0) / 100.0 * spark.height();
                if (started) {
                    path.lineTo(x, y);
                } else {
                    path.moveTo(x, y);
                    started = true;
                }
            }
            painter.drawPath(path);
        }
    }

}

} // namespace tmog::ui
