#pragma once

#include "core/metrics.h"
#include "core/process_actions.h"
#include "ui/theme.h"

#include <QSet>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QTreeWidget;
class QTreeWidgetItem;

namespace tmog::ui {

class PercentBarDelegate;

class ProcessesPage : public QWidget
{
    Q_OBJECT

public:
    explicit ProcessesPage(QWidget *parent = nullptr);

    void apply(const MetricsSnapshot &snapshot);
    void setTheme(const ThemeTokens &theme);

private slots:
    void showContextMenu(const QPoint &position);

private:
    void rebuildTree();
    void applyFilter();
    void refreshDetail();
    void runAction(ProcessAction action, bool confirm);
    void runPriority(ProcessPriority priority);
    const ProcessInfo *selectedProcess() const;

    QLineEdit *m_filter = nullptr;
    QComboBox *m_view = nullptr;
    QLabel *m_counts = nullptr;
    QTreeWidget *m_tree = nullptr;
    PercentBarDelegate *m_cpuDelegate = nullptr;

    QWidget *m_detailBody = nullptr;
    QLabel *m_detailTitle = nullptr;
    QLabel *m_detailPid = nullptr;
    QLabel *m_detailParent = nullptr;
    QLabel *m_detailThreads = nullptr;
    QLabel *m_detailStarted = nullptr;
    QLabel *m_detailUptime = nullptr;
    QLabel *m_detailCpu = nullptr;
    QLabel *m_detailCpuTime = nullptr;
    QLabel *m_detailMemory = nullptr;

    QSet<quint32> m_expanded;
    qint64 m_selectedPid = -1;
    ThemeTokens m_theme;
    MetricsSnapshot m_snapshot;
    bool m_hasSnapshot = false;
};

} // namespace tmog::ui
