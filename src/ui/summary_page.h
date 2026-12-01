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
class QTableWidget;
class QResizeEvent;

namespace tmog::ui {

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
};

} // namespace tmog::ui
