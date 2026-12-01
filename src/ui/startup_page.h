#pragma once

#include "core/metrics.h"
#include "ui/theme.h"

#include <QHash>
#include <QWidget>

class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace tmog::ui {

class StartupPage : public QWidget
{
    Q_OBJECT

public:
    explicit StartupPage(QWidget *parent = nullptr);

    void apply(const MetricsSnapshot &snapshot);
    void setTheme(const ThemeTokens &theme);

private slots:
    void showContextMenu(const QPoint &position);

private:
    void rebuildTable();
    void applyFilter();
    void refreshDetail();
    void toggleSelected(bool enabled);
    const StartupEntry *selectedEntry() const;

    QLineEdit *m_filter = nullptr;
    QLabel *m_counts = nullptr;
    QTreeWidget *m_tree = nullptr;
    QLabel *m_command = nullptr;
    QLabel *m_result = nullptr;
    QPushButton *m_enableButton = nullptr;
    QPushButton *m_disableButton = nullptr;

    QHash<QString, StartupState> m_pending;
    QHash<QString, qint64> m_pendingSince;
    QString m_selectedId;
    ThemeTokens m_theme;
    MetricsSnapshot m_snapshot;
    bool m_hasSnapshot = false;
};

} // namespace tmog::ui
