#pragma once

#include "core/metrics.h"
#include "ui/theme.h"

#include <QWidget>

class QLabel;
class QLineEdit;
class QTreeWidget;
class QTreeWidgetItem;

namespace tmog::ui {

class ConnectionsPage : public QWidget
{
    Q_OBJECT

public:
    explicit ConnectionsPage(QWidget *parent = nullptr);

    void apply(const MetricsSnapshot &snapshot);
    void setTheme(const ThemeTokens &theme);

private slots:
    void showContextMenu(const QPoint &position);

private:
    void rebuildTable();
    void applyFilter();
    void refreshDetail();
    const ConnectionInfo *selectedConnection() const;

    QLineEdit *m_filter = nullptr;
    QLabel *m_counts = nullptr;
    QTreeWidget *m_tree = nullptr;
    QLabel *m_detail = nullptr;

    QString m_selectedKey;
    int m_listening = 0;
    int m_established = 0;
    ThemeTokens m_theme;
    MetricsSnapshot m_snapshot;
    bool m_hasSnapshot = false;
};

} // namespace tmog::ui
