#pragma once

#include "core/metrics.h"
#include "core/service_actions.h"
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

class ServiceWorker : public QObject
{
    Q_OBJECT

public:
    explicit ServiceWorker(QObject *parent = nullptr);

public slots:
    void run(int actionValue, const QString &name);

signals:
    void finished(bool ok, const QString &message, int actionValue, const QString &name);
};

class ServicesPage : public QWidget
{
    Q_OBJECT

public:
    explicit ServicesPage(QWidget *parent = nullptr);
    ~ServicesPage() override;

    void apply(const MetricsSnapshot &snapshot);
    void setTheme(const ThemeTokens &theme);

signals:
    void servicesChanged();
    void runRequested(int actionValue, const QString &name);

private slots:
    void showContextMenu(const QPoint &position);
    void requestAction(int actionValue);
    void onWorkerFinished(bool ok,
                          const QString &message,
                          int actionValue,
                          const QString &name);

private:
    void ensureWorker();
    void rebuildTable();
    void applyFilter();
    void updateCounts();
    void refreshDetail();
    void refreshAudit();
    void updateButtons();
    const ServiceInfo *selectedService() const;

    QLineEdit *m_filter = nullptr;
    QLabel *m_counts = nullptr;
    QPushButton *m_startButton = nullptr;
    QPushButton *m_stopButton = nullptr;
    QPushButton *m_restartButton = nullptr;
    QTreeWidget *m_tree = nullptr;
    QLabel *m_detail = nullptr;
    QLabel *m_audit = nullptr;

    QThread *m_thread = nullptr;
    ServiceWorker *m_worker = nullptr;
    bool m_working = false;
    QString m_selectedName;
    ServiceAccess m_access;
    ThemeTokens m_theme;
    MetricsSnapshot m_snapshot;
    bool m_hasSnapshot = false;
};

} // namespace tmog::ui
