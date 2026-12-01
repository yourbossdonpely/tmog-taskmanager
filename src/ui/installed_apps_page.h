#pragma once

#include "core/metrics.h"
#include "ui/theme.h"

#include <QObject>
#include <QWidget>

class QLabel;
class QLineEdit;
class QPushButton;
class QThread;
class QTreeWidget;
class QTreeWidgetItem;

namespace tmog::ui {

class AppWorker : public QObject
{
    Q_OBJECT

public:
    explicit AppWorker(QObject *parent = nullptr);

public slots:
    void run(const QString &name, const QString &token);

signals:
    void finished(bool ok, const QString &message, const QString &name);
};

class InstalledAppsPage : public QWidget
{
    Q_OBJECT

public:
    explicit InstalledAppsPage(QWidget *parent = nullptr);
    ~InstalledAppsPage() override;

    void apply(const MetricsSnapshot &snapshot);
    void setTheme(const ThemeTokens &theme);

signals:
    void appsChanged();
    void runRequested(const QString &name, const QString &token);

private slots:
    void showContextMenu(const QPoint &position);
    void requestUninstall();
    void onWorkerFinished(bool ok, const QString &message, const QString &name);

private:
    void ensureWorker();
    void rebuildTable();
    void applyFilter();
    void updateCounts();
    void refreshDetail();
    void refreshAudit();
    void updateButtons();
    const InstalledApp *selectedApp() const;

    QLineEdit *m_filter = nullptr;
    QLabel *m_counts = nullptr;
    QPushButton *m_uninstallButton = nullptr;
    QTreeWidget *m_tree = nullptr;
    QLabel *m_detail = nullptr;
    QLabel *m_audit = nullptr;

    QThread *m_thread = nullptr;
    AppWorker *m_worker = nullptr;
    bool m_working = false;
    QString m_selectedName;
    quint64 m_totalBytes = 0;
    ThemeTokens m_theme;
    MetricsSnapshot m_snapshot;
    bool m_hasSnapshot = false;
};

} // namespace tmog::ui
