#pragma once

#include "core/metrics.h"
#include "ui/history_chart.h"
#include "ui/theme.h"

#include <QWidget>

class QLabel;
class QScrollArea;

namespace tmog::ui {

class PowerPage : public QWidget
{
    Q_OBJECT

public:
    explicit PowerPage(QWidget *parent = nullptr);

    void apply(const MetricsSnapshot &snapshot);
    void setTheme(const ThemeTokens &theme);
    void setScrollEnabled(bool enabled);

private:
    void refresh();

    HistoryChart *m_powerChart = nullptr;
    HistoryChart *m_freqChart = nullptr;
    QLabel *m_powerValue = nullptr;
    QLabel *m_powerState = nullptr;
    QLabel *m_powerDetail = nullptr;
    QLabel *m_freqValue = nullptr;
    QLabel *m_freqState = nullptr;
    QLabel *m_freqDetail = nullptr;
    QLabel *m_batteryValue = nullptr;
    QLabel *m_batteryState = nullptr;
    QLabel *m_domainCpu = nullptr;
    QLabel *m_domainGpu = nullptr;
    QLabel *m_domainAne = nullptr;
    QLabel *m_domainFlow = nullptr;
    QLabel *m_freqRows = nullptr;
    QLabel *m_batteryRows = nullptr;

    QVector<TimedSample> m_powerHistory;
    QVector<TimedSample> m_freqHistory;
    ThemeTokens m_theme;
    QScrollArea *m_scroll = nullptr;
    MetricsSnapshot m_snapshot;
    bool m_hasSnapshot = false;
};

} // namespace tmog::ui
