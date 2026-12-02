#pragma once

#include "core/drivers.h"
#include "ui/theme.h"

#include <QWidget>

class QLabel;
class QLineEdit;
class QPushButton;
class QThread;
class QTreeWidget;
class QTreeWidgetItem;

namespace tmog::ui {

// Driver inventory. Enumeration touches the service manager, the registry and
// signature verification, so it runs on a worker thread on demand.
class DriversPage : public QWidget
{
    Q_OBJECT

public:
    explicit DriversPage(QWidget *parent = nullptr);
    ~DriversPage() override;

    void setTheme(const ThemeTokens &theme);

private slots:
    void refresh();
    void showContextMenu(const QPoint &position);

private:
    void applyFilter();
    void updateCounts();
    void refreshDetail();
    void showDrivers(const QVector<DriverInfo> &drivers, const QString &error);
    const DriverInfo *selectedDriver() const;

    QLineEdit *m_filter = nullptr;
    QPushButton *m_refreshButton = nullptr;
    QLabel *m_counts = nullptr;
    QLabel *m_detail = nullptr;
    QTreeWidget *m_tree = nullptr;

    QThread *m_thread = nullptr;
    QVector<DriverInfo> m_drivers;
    QString m_error;
    QString m_selectedName;
    ThemeTokens m_theme;
};

} // namespace tmog::ui
