#pragma once

#include "core/metrics.h"
#include "ui/theme.h"

#include <QWidget>

class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace tmog::ui {

class AppHistoryPage : public QWidget
{
    Q_OBJECT

public:
    explicit AppHistoryPage(QWidget *parent = nullptr);

    void apply(const MetricsSnapshot &snapshot);
    void setTheme(const ThemeTokens &theme);

signals:
    void resetRequested();

private slots:
    void showContextMenu(const QPoint &position);
    void confirmReset();

private:
    void rebuildTable();
    void applyFilter();
    void updateCounts();
    void refreshDetail();
    const AppHistoryEntry *selectedEntry() const;

    QLineEdit *m_filter = nullptr;
    QPushButton *m_resetButton = nullptr;
    QLabel *m_counts = nullptr;
    QTreeWidget *m_tree = nullptr;
    QLabel *m_detail = nullptr;

    QString m_selectedKey;
    double m_totalCpuSeconds = 0.0;
    ThemeTokens m_theme;
    MetricsSnapshot m_snapshot;
    bool m_hasSnapshot = false;
};

} // namespace tmog::ui
