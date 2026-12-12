#pragma once

#include "core/metrics.h"
#include "ui/history_chart.h"
#include "ui/theme.h"

#include <QColor>
#include <QVector>
#include <QWidget>

#include <optional>

class QFrame;
class QLabel;
class QLayout;
class QScrollArea;
class QTableWidget;
class QResizeEvent;

namespace tmog::ui {

// Summary band budget: distribute the content height over the four bands
// (top row, memory, mini row 1, mini row 2) by reference weights, never
// dropping a band below its minimum. When the budget cannot cover the
// minimums the bands keep their minimums and the page scroll area engages
// below the supported window size instead of clipping content.
inline void assignBandHeights(int budget,
                              const int minimums[4],
                              const int weights[4],
                              int assigned[4])
{
    int totalMin = 0;
    for (int i = 0; i < 4; ++i) {
        assigned[i] = minimums[i];
        totalMin += minimums[i];
    }
    if (budget <= totalMin) {
        return;
    }

    bool fixed[4] = {false, false, false, false};
    int remaining = budget;
    int weightSum = 0;
    for (int i = 0; i < 4; ++i) {
        weightSum += weights[i];
    }
    for (int pass = 0; pass < 4; ++pass) {
        bool changed = false;
        for (int index = 0; index < 4; ++index) {
            if (fixed[index] || weightSum <= 0) {
                continue;
            }
            const int share = remaining * weights[index] / weightSum;
            if (share <= minimums[index]) {
                assigned[index] = minimums[index];
                fixed[index] = true;
                remaining -= minimums[index];
                weightSum -= weights[index];
                changed = true;
            }
        }
        if (!changed) {
            break;
        }
    }
    for (int index = 0; index < 4; ++index) {
        if (!fixed[index] && weightSum > 0) {
            assigned[index] = remaining * weights[index] / weightSum;
        }
    }
    int assignedSum = assigned[0] + assigned[1] + assigned[2] + assigned[3];
    for (int index = 0; assignedSum < budget; index = (index + 1) % 4) {
        ++assigned[index];
        ++assignedSum;
    }
}

class ElidedLabel;
class HistoryChart;
class PercentBarDelegate;
class SegmentBar;
class TaxonomyBar;
class VerticalGauge;

class SummaryPage : public QWidget
{
    Q_OBJECT

public:
    explicit SummaryPage(QWidget *parent = nullptr);

    void apply(const MetricsSnapshot &snapshot);
    void setTheme(const ThemeTokens &theme);
    // Page scrollbar shown only when huge text cannot fit one screen.
    void setScrollEnabled(bool enabled);

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    struct MiniCard
    {
        QFrame *frame = nullptr;
        QLabel *value = nullptr;
        ElidedLabel *detail = nullptr;
        QLabel *state = nullptr;
        SegmentBar *bar = nullptr;
        QColor accent;
    };

    QFrame *createMini(const QString &title,
                       const QString &iconKey,
                       const QColor &accent,
                       bool hasBar,
                       MiniCard &card,
                       QWidget *parent);
    void styleMini(MiniCard &card);
    void applyMini(MiniCard &card,
                   const Reading &reading,
                   const QString &value,
                   const QString &detail,
                   double fraction);
    void refreshCharts();
    void applyReadings();
    void layoutBands();
    void refreshProcessTable();

    VerticalGauge *m_cpuGauge = nullptr;
    VerticalGauge *m_memoryGauge = nullptr;
    VerticalGauge *m_storageGauge = nullptr;
    VerticalGauge *m_pressureGauge = nullptr;

    HistoryChart *m_cpuChart = nullptr;
    HistoryChart *m_memoryChart = nullptr;

    QLabel *m_cpuValue = nullptr;
    QLabel *m_cpuState = nullptr;
    ElidedLabel *m_cpuDetail = nullptr;
    QTableWidget *m_processTable = nullptr;
    QLabel *m_processTotal = nullptr;
    PercentBarDelegate *m_cpuDelegate = nullptr;
    QLabel *m_memoryValue = nullptr;
    ElidedLabel *m_memoryDetail = nullptr;
    TaxonomyBar *m_taxonomyBar = nullptr;

    QFrame *m_topBand[3] = {nullptr, nullptr, nullptr};
    QFrame *m_memoryBand = nullptr;

    MiniCard m_storageCard;
    MiniCard m_networkCard;
    MiniCard m_processCard;
    MiniCard m_pressureCard;
    MiniCard m_cpuCard;
    MiniCard m_memoryCard;

    QVector<TimedSample> m_cpuHistory;
    QVector<TimedSample> m_memoryHistory;

    ThemeTokens m_theme;
    MetricsSnapshot m_snapshot;
    bool m_hasSnapshot = false;
    QScrollArea *m_scroll = nullptr;
    QLayout *m_processTop = nullptr;
};

} // namespace tmog::ui
