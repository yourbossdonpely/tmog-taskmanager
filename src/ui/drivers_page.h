#pragma once

#include "core/drivers.h"
#include "core/drivers_parse.h"
#include "ui/theme.h"

#include <QWidget>

#include <functional>

class QLabel;
class QLineEdit;
class QPushButton;
class QTabWidget;
class QThread;
class QTreeWidget;

namespace tmog::ui {

// Driver inventory in two views: kernel driver services, and present PnP
// devices with installed-driver metadata plus an on-demand Windows Update
// availability check. Enumeration touches the service manager, the registry,
// SetupAPI and (for the update check) the network, so everything runs on a
// worker thread on demand.
class DriversPage : public QWidget
{
    Q_OBJECT

public:
    explicit DriversPage(QWidget *parent = nullptr);
    ~DriversPage() override;

    void setTheme(const ThemeTokens &theme);

private slots:
    void refresh();
    void checkForUpdates();
    void showContextMenu(const QPoint &position);

private:
    static constexpr int kServicesTab = 0;
    static constexpr int kDevicesTab = 1;

    void runWorker(const QString &busyText, const std::function<void()> &work);
    void applyFilter();
    void updateCounts();
    void updateButtons();
    void refreshDetail();
    void refreshDeviceDetail();
    void showDrivers(const QVector<DriverInfo> &drivers, const QString &error);
    void showDevices(const QVector<PnpDeviceInfo> &devices, const QString &error);
    void showWuOffers(const QVector<WuDriverOffer> &offers, const QString &error);
    void backUpDevice(const QString &name, const QString &inf);
    void showBackupResult(const QString &name,
                          const DriverBackupResult &result,
                          const QString &error);
    const DriverInfo *selectedDriver() const;
    const PnpDeviceInfo *selectedDevice() const;
    const WuDriverOffer *matchedOffer(int row) const;
    QString deviceUpdateText(int row) const;
    QTreeWidget *activeTree() const;

    QLineEdit *m_filter = nullptr;
    QPushButton *m_refreshButton = nullptr;
    QPushButton *m_wuButton = nullptr;
    QLabel *m_counts = nullptr;
    QLabel *m_detailTitle = nullptr;
    QLabel *m_detail = nullptr;
    QTabWidget *m_tabs = nullptr;
    QTreeWidget *m_tree = nullptr;
    QTreeWidget *m_devicesTree = nullptr;

    QThread *m_thread = nullptr;
    QVector<DriverInfo> m_drivers;
    QString m_error;
    QVector<PnpDeviceInfo> m_devices;
    QString m_devicesError;
    QVector<WuDriverOffer> m_wuOffers;
    QVector<int> m_wuMatch;
    QString m_wuError;
    bool m_wuChecked = false;
    QString m_selectedName;
    ThemeTokens m_theme;
};

} // namespace tmog::ui
