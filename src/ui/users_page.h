#pragma once

#include "core/metrics.h"
#include "ui/theme.h"

#include <QWidget>

class QLabel;
class QLineEdit;
class QTreeWidget;
class QTreeWidgetItem;

namespace tmog::ui {

class UsersPage : public QWidget
{
    Q_OBJECT

public:
    explicit UsersPage(QWidget *parent = nullptr);

    void apply(const MetricsSnapshot &snapshot);
    void setTheme(const ThemeTokens &theme);

private slots:
    void showSessionMenu(const QPoint &position);
    void showAccountMenu(const QPoint &position);

private:
    void rebuildTables();
    void rebuildSessions();
    void rebuildAccounts();
    void applyFilter();
    void updateCounts();
    void refreshDetail();
    const SessionInfo *selectedSession() const;
    const UserInfo *selectedAccount() const;

    QLineEdit *m_filter = nullptr;
    QLabel *m_counts = nullptr;
    QTreeWidget *m_sessions = nullptr;
    QTreeWidget *m_accounts = nullptr;
    QLabel *m_detail = nullptr;

    QString m_selectedSession;
    QString m_selectedAccount;
    bool m_detailFromSessions = true;
    bool m_updatingSelection = false;
    ThemeTokens m_theme;
    MetricsSnapshot m_snapshot;
    bool m_hasSnapshot = false;
};

} // namespace tmog::ui
