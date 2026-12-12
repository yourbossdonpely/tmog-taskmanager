#pragma once

#include "core/metrics.h"
#include "ui/theme.h"

#include <QWidget>

class QFormLayout;
class QLabel;
class QScrollArea;

namespace tmog::ui {

class SystemInfoPage : public QWidget
{
    Q_OBJECT

public:
    explicit SystemInfoPage(QWidget *parent = nullptr);

    void apply(const MetricsSnapshot &snapshot);
    void setTheme(const ThemeTokens &theme);
    void setScrollEnabled(bool enabled);

private:
    void refresh();
    void copySummary() const;

    QLabel *m_osName = nullptr;
    QLabel *m_kernel = nullptr;
    QLabel *m_arch = nullptr;
    QLabel *m_hostname = nullptr;
    QLabel *m_uptime = nullptr;
    QLabel *m_boot = nullptr;
    QLabel *m_cpuModel = nullptr;
    QLabel *m_cpuLogical = nullptr;
    QLabel *m_cpuPhysical = nullptr;
    QLabel *m_cpuTopology = nullptr;
    QLabel *m_memTotal = nullptr;
    QLabel *m_swapTotal = nullptr;
    QFormLayout *m_gpuForm = nullptr;
    QString m_gpuSignature;

    ThemeTokens m_theme;
    QScrollArea *m_scroll = nullptr;
    MetricsSnapshot m_snapshot;
    bool m_hasSnapshot = false;
};

} // namespace tmog::ui
