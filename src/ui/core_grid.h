#pragma once

#include "core/metrics.h"
#include "ui/theme.h"

#include <QVector>
#include <QWidget>

#include <optional>

namespace tmog::ui {

// Compact per-logical-processor grid: one cell per core with its label, the
// latest utilization and a sparkline of recent samples. Drawing every core in a
// single paint keeps a 24-core machine cheap to update twice a second.
class CoreGrid : public QWidget
{
    Q_OBJECT

public:
    explicit CoreGrid(QWidget *parent = nullptr);

    // Appends one sample per core. An unavailable reading breaks that core's
    // sparkline instead of inventing a value.
    void setCores(const QVector<CoreLoad> &cores, const ThemeTokens &theme);
    void setTheme(const ThemeTokens &theme);

    int coreCount() const { return m_tracks.size(); }
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    struct Track
    {
        QString label;
        QVector<double> history; // NaN marks a gap
        std::optional<double> latest;
        QString detail;
        bool available = false;
    };

    static constexpr int kHistoryLimit = 60;

    void refit();

    QVector<Track> m_tracks;
    ThemeTokens m_theme;
    int m_columns = 6;
    int m_cellHeight = 40;
};

} // namespace tmog::ui
