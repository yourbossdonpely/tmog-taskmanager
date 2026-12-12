#pragma once

#include "core/metrics.h"
#include "ui/history_chart.h"
#include "ui/theme.h"

#include <QFrame>
#include <QVector>
#include <QWidget>

#include <optional>

class QEvent;
class QLabel;
class QScrollArea;

namespace tmog::ui {

class CoreGrid;
class HistoryChart;

class PerformancePage : public QWidget
{
    Q_OBJECT

public:
    explicit PerformancePage(QWidget *parent = nullptr);

    void apply(const MetricsSnapshot &snapshot);
    void setTheme(const ThemeTokens &theme);
    void setScrollEnabled(bool enabled);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum class Subsystem {
        Cpu = 0,
        Memory,
        Network,
        Storage,
        Pressure,
        Temperature,
        Power,
        Gpu,
    };

    struct Row
    {
        QFrame *frame = nullptr;
        QLabel *value = nullptr;
        QLabel *detail = nullptr;
        QColor accent;
    };

    void buildRail(QWidget *parent);
    void buildDetail(QWidget *parent);
    void selectSubsystem(Subsystem subsystem);
    void refreshDetail();
    void refreshRows();
    void styleRow(Subsystem subsystem);

    QFrame *m_rail = nullptr;
    QFrame *m_detailCard = nullptr;
    Row m_rows[8];
    Subsystem m_selected = Subsystem::Cpu;

    QWidget *m_coreSection = nullptr;
    CoreGrid *m_coreGrid = nullptr;
    HistoryChart *m_chart = nullptr;
    QLabel *m_title = nullptr;
    QLabel *m_value = nullptr;
    QLabel *m_state = nullptr;
    QLabel *m_detail = nullptr;
    QLabel *m_source = nullptr;
    QLabel *m_legendPrimary = nullptr;
    QLabel *m_legendSecondary = nullptr;
    QLabel *m_statCurrent = nullptr;
    QLabel *m_statAverage = nullptr;
    QLabel *m_statPeak = nullptr;
    QLabel *m_statSamples = nullptr;
    QLabel *m_railProcesses = nullptr;
    QLabel *m_railCpus = nullptr;
    QLabel *m_railSamples = nullptr;

    QVector<TimedSample> m_cpuHistory;
    QVector<TimedSample> m_memoryHistory;
    QVector<TimedSample> m_downHistory;
    QVector<TimedSample> m_upHistory;
    QVector<TimedSample> m_storageHistory;
    QVector<TimedSample> m_pressureHistory;
    QVector<TimedSample> m_tempHistory;
    QVector<TimedSample> m_powerHistory;
    QVector<TimedSample> m_gpuHistory;

    ThemeTokens m_theme;
    QScrollArea *m_scroll = nullptr;
    MetricsSnapshot m_snapshot;
    bool m_hasSnapshot = false;
};

} // namespace tmog::ui
