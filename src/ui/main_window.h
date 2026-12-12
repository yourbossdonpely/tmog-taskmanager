#pragma once

#include "core/metrics.h"

#include <QColor>
#include <QMainWindow>
#include <QString>
#include <QVector>

class QAction;
class QActionGroup;
#include "core/updater.h"

class QCloseEvent;
class QNetworkAccessManager;
class QPaintEvent;
class QResizeEvent;
class QLabel;
class QListWidget;
class QMenu;
class QStackedWidget;
class QTimer;
class QToolButton;

namespace tmog {
class Settings;
}

namespace tmog::ui {

class AppHistoryPage;
class BenchmarksPage;
class ConnectionsPage;
class DeepSpacePage;
class DriversPage;
class FlightRecorderPage;
class InstalledAppsPage;
class LineIcon;
class NavDelegate;
class PerformancePage;
class PowerPage;
class ProcessesPage;
class StartupPage;
class SummaryPage;
class ServicesPage;
class SystemInfoPage;
class UsersPage;

struct Destination
{
    QString id;
    QString title;
    QString subtitle;
    QString note;
    QString group;
    QString iconKey;
    QColor accent;
};

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(Settings &settings, QWidget *parent = nullptr);

    // Verification hooks for --smoke-gui: walk every destination and paint it
    // without persisting the navigation choice.
    int destinationCount() const;
    int currentDestination() const;
    QWidget *currentPageWidget() const;
    void showDestinationForVerification(int index);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void fitNavigation();
    void buildDestinations();
    void buildSidebar();
    void buildPageHeader();
    void buildMenus();
    void buildStatusBar();
    void buildPages();

    void updatePageHeader();
    void showAppMenu();
    void sampleNow();
    void updateProviderStatus(const MetricsSnapshot &snapshot);
    void navigateTo(int destinationIndex, bool persist = true);
    void openPalette();
    void openSettings();
    void showAbout();
    void checkForUpdates(bool manual);
    void offerUpdate(const tmog::UpdateManifest &manifest);
    void downloadUpdate(const tmog::UpdateAsset &asset);
    void installDownloadedUpdate(const QString &path, const tmog::UpdateAsset &asset);
    void applyAppearance(const QString &themeId, int textScalePercent);
    void updateThemeChecks();

    Settings &m_settings;
    QVector<Destination> m_destinations;
    QWidget *m_sidebar = nullptr;
    QListWidget *m_nav = nullptr;
    NavDelegate *m_navDelegate = nullptr;
    QWidget *m_pageHeader = nullptr;
    LineIcon *m_pageIcon = nullptr;
    QLabel *m_pageTitle = nullptr;
    QToolButton *m_menuButton = nullptr;
    QToolButton *m_themeButton = nullptr;
    QStackedWidget *m_pages = nullptr;
    QActionGroup *m_themeGroup = nullptr;
    QActionGroup *m_scaleGroup = nullptr;
    QLabel *m_statusDot = nullptr;
    QLabel *m_statusLeft = nullptr;
    QLabel *m_versionLabel = nullptr;
    AppHistoryPage *m_appHistoryPage = nullptr;
    BenchmarksPage *m_benchmarksPage = nullptr;
    ConnectionsPage *m_connectionsPage = nullptr;
    DeepSpacePage *m_deepSpacePage = nullptr;
    DriversPage *m_driversPage = nullptr;
    FlightRecorderPage *m_flightRecorderPage = nullptr;
    StartupPage *m_startupPage = nullptr;
    SummaryPage *m_summaryPage = nullptr;
    PerformancePage *m_performancePage = nullptr;
    ProcessesPage *m_processesPage = nullptr;
    PowerPage *m_powerPage = nullptr;
    ServicesPage *m_servicesPage = nullptr;
    InstalledAppsPage *m_installedAppsPage = nullptr;
    SystemInfoPage *m_systemInfoPage = nullptr;
    UsersPage *m_usersPage = nullptr;
    MetricsSampler m_sampler;
    MetricsSnapshot m_lastSnapshot;
    QTimer *m_sampleTimer = nullptr;
    QString m_themeId;
    int m_textScale = 100;
    int m_navPitch = -1;
    int m_navHeaderPitch = -1;
    bool m_edgeCursor = false;
    QNetworkAccessManager *m_network = nullptr;
    bool m_updateBusy = false;
    int m_refreshMs = 1000;
    bool m_hasSnapshot = false;
};

} // namespace tmog::ui
