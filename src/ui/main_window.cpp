#include "ui/main_window.h"

#include "core/settings.h"
#include "core/version.h"
#include "ui/command_palette.h"
#include "ui/destination_page.h"
#include "ui/icons.h"
#include "ui/nav_delegate.h"
#include "ui/app_history_page.h"
#include "ui/benchmarks_page.h"
#include "ui/connections_page.h"
#include "ui/deep_space_page.h"
#include "ui/drivers_page.h"
#include "ui/flight_recorder_page.h"
#include "ui/performance_page.h"
#include "ui/processes_page.h"
#include "ui/power_page.h"
#include "ui/system_info_page.h"
#include "ui/reading_style.h"
#include "ui/settings_dialog.h"
#include "ui/startup_page.h"
#include "ui/installed_apps_page.h"
#include "ui/services_page.h"
#include "ui/summary_page.h"
#include "ui/theme.h"
#include "ui/users_page.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeySequence>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPoint>
#include <QPushButton>
#include <QStackedWidget>
#include <QCryptographicHash>
#include <QCloseEvent>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProgressDialog>
#include <QStandardPaths>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QResizeEvent>
#include <QStatusBar>
#include <QStringList>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWindow>

namespace tmog::ui {

namespace {

template <typename Context, typename Slot>
QAction *addMenuAction(QMenu *menu, const QString &text, const QKeySequence &shortcut, Context *context, Slot slot)
{
    auto *action = menu->addAction(text);
    if (!shortcut.isEmpty()) {
        action->setShortcut(shortcut);
    }
    QObject::connect(action, &QAction::triggered, context, slot);
    return action;
}

QIcon makeLineIcon(const QString &key, const QColor &color, int logicalSize = 18)
{
    const int pixelSize = logicalSize * 2;
    QPixmap pixmap(pixelSize, pixelSize);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    drawLineIcon(painter,
                 key,
                 QRectF(4.0, 4.0, pixelSize - 8.0, pixelSize - 8.0),
                 color,
                 2.8);
    pixmap.setDevicePixelRatio(2.0);
    return QIcon(pixmap);
}

} // namespace

MainWindow::MainWindow(Settings &settings, QWidget *parent)
    : QMainWindow(parent)
    , m_settings(settings)
{
    setWindowTitle(tmog::productName());
    setWindowIcon(QIcon(QStringLiteral(":/icons/app.png")));
    resize(1800, 1156);
    setMinimumSize(1200, 760);

#ifdef Q_OS_WIN
    // Frameless like the macOS reference: our traffic lights own the corner
    // buttons, paintEvent draws the rounded panel, the header drags the
    // window and the edges resize it (eventFilter).
    setWindowFlags(windowFlags() | Qt::FramelessWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    qApp->installEventFilter(this);
#endif

    buildDestinations();
    buildSidebar();
    buildPages();
    buildMenus();
    buildStatusBar();

    m_themeId = m_settings.getString(QStringLiteral("appearance/theme"), QStringLiteral("glass"));
    m_textScale = qBound(100, m_settings.getInt(QStringLiteral("appearance/text_scale"), 100), 200);
    applyAppearance(m_themeId, m_textScale);

    m_refreshMs = qBound(250, m_settings.getInt(QStringLiteral("sampling/refresh_ms"), 1000), 10000);
    m_sampleTimer = new QTimer(this);
    m_sampleTimer->setInterval(m_refreshMs);
    connect(m_sampleTimer, &QTimer::timeout, this, &MainWindow::sampleNow);
    m_sampleTimer->start();
    sampleNow();

    const QString saved = m_settings.getString(
        QStringLiteral("navigation/last_destination"), QStringLiteral("summary"));
    int index = 0;
    for (int i = 0; i < m_destinations.size(); ++i) {
        if (m_destinations.at(i).id == saved) {
            index = i;
            break;
        }
    }
    navigateTo(index);

    const QString savedGeometry = m_settings.getString(QStringLiteral("window/geometry"));
    if (!savedGeometry.isEmpty()) {
        restoreGeometry(QByteArray::fromBase64(savedGeometry.toLatin1()));
    }

    m_network = new QNetworkAccessManager(this);
    if (m_settings.getBool(QStringLiteral("updates/auto_check"), true)) {
        QTimer::singleShot(4000, this, [this]() { checkForUpdates(false); });
    }
}

void MainWindow::buildDestinations()
{
    m_destinations = {
        {QStringLiteral("summary"), QStringLiteral("Summary"),
         QStringLiteral("One glance at the whole machine."),
         QStringLiteral("CPU, memory, storage, network and process pressure at a glance."),
         QStringLiteral("OBSERVE"), QStringLiteral("summary"), QColor("#70e06a")},
        {QStringLiteral("performance"), QStringLiteral("Performance"),
         QStringLiteral("History for every subsystem."),
         QStringLiteral("Per-subsystem history for CPU, memory, storage, network and process pressure."),
         QStringLiteral("OBSERVE"), QStringLiteral("performance"), QColor("#70e06a")},
        {QStringLiteral("processes"), QStringLiteral("Processes"),
         QStringLiteral("What is spending your machine."),
         QStringLiteral("A sortable, filterable process tree with identity-safe actions."),
         QStringLiteral("OBSERVE"), QStringLiteral("processes"), QColor("#d178ff")},
        {QStringLiteral("system-info"), QStringLiteral("System Information"),
         QStringLiteral("Hardware, firmware and the running system."),
         QStringLiteral("Hardware, firmware, operating system and boot details."),
         QStringLiteral("SYSTEM"), QStringLiteral("system-info"), QColor("#7fa7ff")},
        {QStringLiteral("app-history"), QStringLiteral("App History"),
         QStringLiteral("How applications spend resources over time."),
         QStringLiteral("Per-application CPU, memory, network and energy history across sessions."),
         QStringLiteral("SYSTEM"), QStringLiteral("app-history"), QColor("#5b9dff")},
        {QStringLiteral("startup-apps"), QStringLiteral("Startup Apps"),
         QStringLiteral("What starts with your session."),
         QStringLiteral("See and control what starts with your session."),
         QStringLiteral("SYSTEM"), QStringLiteral("startup-apps"), QColor("#59d98e")},
        {QStringLiteral("users"), QStringLiteral("Users"),
         QStringLiteral("Local accounts and active sessions."),
         QStringLiteral("Local accounts, session type and login time."),
         QStringLiteral("SYSTEM"), QStringLiteral("users"), QColor("#ffe066")},
        {QStringLiteral("services"), QStringLiteral("Services"),
         QStringLiteral("Background services and their state."),
         QStringLiteral("Service state and startup type, with permission-aware controls."),
         QStringLiteral("SYSTEM"), QStringLiteral("services"), QColor("#ff9d5c")},
        {QStringLiteral("power-freq"), QStringLiteral("Power and Frequency"),
         QStringLiteral("Watts, clocks and battery."),
         QStringLiteral("Watts, battery state, clocks and per-process energy where the OS exposes it."),
         QStringLiteral("POWER & NETWORK"), QStringLiteral("power-freq"), QColor("#ffe066")},
        {QStringLiteral("flight-recorder"), QStringLiteral("Flight Recorder"),
         QStringLiteral("Record a slowdown, then replay it."),
         QStringLiteral("Record the live snapshot stream and scrub back through the cause."),
         QStringLiteral("POWER & NETWORK"), QStringLiteral("flight-recorder"), QColor("#ff6b6b")},
        {QStringLiteral("connections"), QStringLiteral("Connections"),
         QStringLiteral("Endpoints and the processes that own them."),
         QStringLiteral("TCP and UDP endpoints with the process that owns them."),
         QStringLiteral("POWER & NETWORK"), QStringLiteral("connections"), QColor("#5b9dff")},
        {QStringLiteral("installed-apps"), QStringLiteral("Installed Apps"),
         QStringLiteral("What is installed and how large it is."),
         QStringLiteral("Installed software inventory and uninstall entry points."),
         QStringLiteral("STORAGE & APPS"), QStringLiteral("installed-apps"), QColor("#7fa7ff")},
        {QStringLiteral("drivers"), QStringLiteral("Drivers"),
         QStringLiteral("Loaded drivers, versions and signing."),
         QStringLiteral("Loaded kernel drivers, publishers, versions and signature state."),
         QStringLiteral("STORAGE & APPS"), QStringLiteral("drivers"), QColor("#ff9d5c")},
        {QStringLiteral("deep-space"), QStringLiteral("Deep Space"),
         QStringLiteral("Map every byte on the disk."),
         QStringLiteral("Find the largest folders and files with a local, cancellable scan."),
         QStringLiteral("STORAGE & APPS"), QStringLiteral("deep-space"), QColor("#59d98e")},
        {QStringLiteral("benchmarks"), QStringLiteral("Benchmarks"),
         QStringLiteral("Local measurements with a stated method."),
         QStringLiteral("Local CPU, memory, disk and GPU measurements with published methodology."),
         QStringLiteral("TOOLS"), QStringLiteral("benchmarks"), QColor("#ff9d5c")},
    };
}

void MainWindow::buildSidebar()
{
    auto *central = new QWidget(this);
    auto *layout = new QHBoxLayout(central);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(10);

    auto *sidebar = new QWidget(central);
    sidebar->setObjectName(QStringLiteral("Sidebar"));
    sidebar->setFixedWidth(262);
    m_sidebar = sidebar;
    auto *sideLayout = new QVBoxLayout(sidebar);
    sideLayout->setContentsMargins(0, 0, 0, 0);
    sideLayout->setSpacing(0);
    sideLayout->addSpacing(10);

    m_nav = new QListWidget(sidebar);
    m_nav->setObjectName(QStringLiteral("Nav"));
    m_nav->setFrameShape(QFrame::NoFrame);
    m_nav->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // The pitch fit guarantees every destination is visible at supported
    // window sizes, so the rail never shows a scrollbar.
    m_nav->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_nav->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_nav->setMinimumHeight(0);
    m_nav->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Ignored);
    m_nav->setSelectionMode(QAbstractItemView::SingleSelection);
    m_nav->setIconSize(QSize(20, 20));
    m_nav->setSpacing(0);
    m_navDelegate = new NavDelegate(m_nav);
    m_nav->setItemDelegate(m_navDelegate);

    QString currentGroup;
    for (int index = 0; index < m_destinations.size(); ++index) {
        const auto &destination = m_destinations.at(index);
        if (destination.group != currentGroup) {
            currentGroup = destination.group;
            auto *header = new QListWidgetItem(currentGroup, m_nav);
            header->setFlags(Qt::NoItemFlags);
            header->setData(NavDelegate::TypeRole, NavDelegate::Header);
        }
        auto *item = new QListWidgetItem(destination.title, m_nav);
        item->setData(Qt::UserRole, index);
        item->setData(NavDelegate::TypeRole, NavDelegate::Destination);
        item->setData(NavDelegate::IconRole, destination.iconKey);
    }
    sideLayout->addWidget(m_nav, 1);

    auto *brand = new QWidget(sidebar);
    brand->setObjectName(QStringLiteral("BrandBlock"));
    auto *brandLayout = new QVBoxLayout(brand);
    brandLayout->setContentsMargins(24, 6, 20, 2);
    brandLayout->setSpacing(1);
    auto *mark = new QLabel(QStringLiteral("TMOG"), brand);
    mark->setObjectName(QStringLiteral("BrandMark"));
    auto *line = new QLabel(QStringLiteral("TASKMANAGEROG"), brand);
    line->setObjectName(QStringLiteral("BrandLine"));
    auto *byline = new QLabel(QStringLiteral("by Don PELY"), brand);
    byline->setObjectName(QStringLiteral("BrandByline"));
    brandLayout->addWidget(mark);
    brandLayout->addWidget(line);
    brandLayout->addWidget(byline);
    sideLayout->addWidget(brand);

    auto *footer = new QWidget(sidebar);
    footer->setObjectName(QStringLiteral("SidebarFooter"));
    auto *footerLayout = new QHBoxLayout(footer);
    footerLayout->setContentsMargins(10, 6, 10, 6);
    footerLayout->setSpacing(8);

    const QColor footerIcon = themeById(QStringLiteral("dark")).textMuted;
    auto *settingsButton = new QPushButton(QStringLiteral("Settings"), footer);
    settingsButton->setObjectName(QStringLiteral("FooterButton"));
    settingsButton->setProperty("iconKey", QStringLiteral("settings"));
    settingsButton->setIcon(makeLineIcon(QStringLiteral("settings"), footerIcon));
    settingsButton->setIconSize(QSize(18, 18));
    auto *colorsButton = new QPushButton(QStringLiteral("Colors"), footer);
    colorsButton->setObjectName(QStringLiteral("FooterButton"));
    colorsButton->setProperty("iconKey", QStringLiteral("colors"));
    colorsButton->setIcon(makeLineIcon(QStringLiteral("colors"), footerIcon));
    colorsButton->setIconSize(QSize(18, 18));
    footerLayout->addWidget(settingsButton, 1);
    footerLayout->addWidget(colorsButton, 1);
    sideLayout->addWidget(footer);

    connect(m_nav, &QListWidget::currentRowChanged, this, [this](int row) {
        const auto *item = m_nav->item(row);
        if (!item || !(item->flags() & Qt::ItemIsEnabled)) {
            return;
        }
        navigateTo(item->data(Qt::UserRole).toInt());
    });

    connect(settingsButton, &QPushButton::clicked, this, &MainWindow::openSettings);
    connect(colorsButton, &QPushButton::clicked, this, [this, colorsButton]() {
        QMenu menu(colorsButton);
        menu.setTitle(QStringLiteral("Colors"));
        for (const auto &theme : themes()) {
            auto *action = menu.addAction(theme.name);
            action->setCheckable(true);
            action->setChecked(theme.id == m_themeId);
            connect(action, &QAction::triggered, this, [this, id = theme.id]() {
                applyAppearance(id, m_textScale);
            });
        }
        menu.exec(colorsButton->mapToGlobal(QPoint(0, -menu.sizeHint().height() - 4)));
    });

    layout->addWidget(sidebar);

    auto *right = new QWidget(central);
    auto *rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(10);

    buildPageHeader();
    rightLayout->addWidget(m_pageHeader);

    m_pages = new QStackedWidget(right);
    m_pages->setObjectName(QStringLiteral("Pages"));
    rightLayout->addWidget(m_pages, 1);
    layout->addWidget(right, 1);
    setCentralWidget(central);
}

void MainWindow::buildPageHeader()
{
    m_pageHeader = new QWidget(this);
    m_pageHeader->setObjectName(QStringLiteral("PageHeader"));
    m_pageHeader->setFixedHeight(64);

    auto *layout = new QHBoxLayout(m_pageHeader);
    layout->setContentsMargins(16, 0, 16, 0);
    layout->setSpacing(12);

#ifndef Q_OS_MACOS
    // macOS-style traffic lights; native buttons own this corner on macOS.
    const auto trafficLight = [this](const QString &color, const QString &hover, const QString &tip) {
        auto *button = new QPushButton(m_pageHeader);
        button->setFixedSize(12, 12);
        button->setToolTip(tip);
        button->setStyleSheet(QStringLiteral("QPushButton{background:%1;border:1px solid rgba(0,0,0,0.14);border-radius:6px} "
                                             "QPushButton:hover{background:%2}")
                                  .arg(color, hover));
        return button;
    };
    auto *red = trafficLight(QStringLiteral("#ff5f57"), QStringLiteral("#ff3b30"),
                             QStringLiteral("Close"));
    connect(red, &QPushButton::clicked, this, &QWidget::close);
    auto *yellow = trafficLight(QStringLiteral("#febc2e"), QStringLiteral("#ffcc00"),
                                QStringLiteral("Minimise"));
    connect(yellow, &QPushButton::clicked, this, [this]() { showMinimized(); });
    auto *green = trafficLight(QStringLiteral("#28c840"), QStringLiteral("#1fb935"),
                               QStringLiteral("Maximise"));
    connect(green, &QPushButton::clicked, this, [this]() {
        if (isMaximized()) {
            showNormal();
        } else {
            showMaximized();
        }
    });
    layout->addWidget(red, 0, Qt::AlignVCenter);
    layout->addWidget(yellow, 0, Qt::AlignVCenter);
    layout->addWidget(green, 0, Qt::AlignVCenter);
    layout->addSpacing(8);
#endif

    m_pageIcon = new LineIcon(QStringLiteral("summary"), m_pageHeader);
    m_pageIcon->setIconSize(22);
    m_pageIcon->setColor(themeById(QStringLiteral("dark")).textMuted);
    layout->addWidget(m_pageIcon, 0, Qt::AlignVCenter);

    m_pageTitle = new QLabel(QStringLiteral("Summary"), m_pageHeader);
    m_pageTitle->setObjectName(QStringLiteral("PageTitle"));
    layout->addWidget(m_pageTitle, 0, Qt::AlignVCenter);
    layout->addStretch();

#ifndef Q_OS_MACOS
    m_themeButton = new QToolButton(m_pageHeader);
    m_themeButton->setObjectName(QStringLiteral("HeaderMenuButton"));
    m_themeButton->setToolTip(QStringLiteral("Switch theme"));
    m_themeButton->setIcon(makeLineIcon(QStringLiteral("colors"),
                                        themeById(QStringLiteral("dark")).textMuted));
    m_themeButton->setIconSize(QSize(18, 18));
    m_themeButton->setFixedSize(28, 28);
    connect(m_themeButton, &QToolButton::clicked, this, [this]() {
        if (!m_themeButton) {
            return;
        }
        QMenu menu(this);
        for (const auto &theme : themes()) {
            auto *action = menu.addAction(theme.name);
            action->setCheckable(true);
            action->setChecked(theme.id == m_themeId);
            connect(action, &QAction::triggered, this, [this, id = theme.id]() {
                applyAppearance(id, m_textScale);
            });
        }
        menu.exec(m_themeButton->mapToGlobal(QPoint(0, m_themeButton->height() + 4)));
    });
    layout->addWidget(m_themeButton, 0, Qt::AlignVCenter);
    m_menuButton = new QToolButton(m_pageHeader);
    m_menuButton->setObjectName(QStringLiteral("HeaderMenuButton"));
    m_menuButton->setToolTip(QStringLiteral("Application menu"));
    m_menuButton->setIcon(makeLineIcon(QStringLiteral("menu"),
                                       themeById(QStringLiteral("dark")).textMuted));
    m_menuButton->setIconSize(QSize(18, 18));
    m_menuButton->setFixedSize(28, 28);
    connect(m_menuButton, &QToolButton::clicked, this, &MainWindow::showAppMenu);
    layout->addWidget(m_menuButton, 0, Qt::AlignVCenter);
#endif
    m_pageHeader->installEventFilter(this);
}

void MainWindow::showAppMenu()
{
    if (!m_menuButton) {
        return;
    }
    QMenu menu(this);
    for (QAction *top : menuBar()->actions()) {
        if (QMenu *submenu = top->menu()) {
            QMenu *copy = menu.addMenu(submenu->title());
            copy->addActions(submenu->actions());
        }
    }
    menu.exec(m_menuButton->mapToGlobal(QPoint(0, m_menuButton->height() + 4)));
}

void MainWindow::buildPages()
{
    for (const auto &destination : m_destinations) {
        if (destination.id == QStringLiteral("summary")) {
            m_summaryPage = new SummaryPage(m_pages);
            m_pages->addWidget(m_summaryPage);
        } else if (destination.id == QStringLiteral("performance")) {
            m_performancePage = new PerformancePage(m_pages);
            m_pages->addWidget(m_performancePage);
        } else if (destination.id == QStringLiteral("processes")) {
            m_processesPage = new ProcessesPage(m_pages);
            m_pages->addWidget(m_processesPage);
        } else if (destination.id == QStringLiteral("power-freq")) {
            m_powerPage = new PowerPage(m_pages);
            m_pages->addWidget(m_powerPage);
        } else if (destination.id == QStringLiteral("system-info")) {
            m_systemInfoPage = new SystemInfoPage(m_pages);
            m_pages->addWidget(m_systemInfoPage);
        } else if (destination.id == QStringLiteral("startup-apps")) {
            m_startupPage = new StartupPage(m_pages);
            m_pages->addWidget(m_startupPage);
        } else if (destination.id == QStringLiteral("connections")) {
            m_connectionsPage = new ConnectionsPage(m_pages);
            m_pages->addWidget(m_connectionsPage);
        } else if (destination.id == QStringLiteral("installed-apps")) {
            m_installedAppsPage = new InstalledAppsPage(m_pages);
            m_pages->addWidget(m_installedAppsPage);
            connect(m_installedAppsPage, &InstalledAppsPage::appsChanged, this, [this]() {
                m_sampler.resetAppsCache();
                sampleNow();
            });
        } else if (destination.id == QStringLiteral("services")) {
            m_servicesPage = new ServicesPage(m_pages);
            m_pages->addWidget(m_servicesPage);
            connect(m_servicesPage, &ServicesPage::servicesChanged, this, [this]() {
                m_sampler.resetServicesCache();
                sampleNow();
            });
        } else if (destination.id == QStringLiteral("users")) {
            m_usersPage = new UsersPage(m_pages);
            m_pages->addWidget(m_usersPage);
        } else if (destination.id == QStringLiteral("app-history")) {
            m_appHistoryPage = new AppHistoryPage(m_pages);
            m_pages->addWidget(m_appHistoryPage);
            connect(m_appHistoryPage, &AppHistoryPage::resetRequested, this, [this]() {
                m_sampler.resetAppHistory();
                sampleNow();
            });
        } else if (destination.id == QStringLiteral("benchmarks")) {
            m_benchmarksPage = new BenchmarksPage(m_pages);
            m_pages->addWidget(m_benchmarksPage);
        } else if (destination.id == QStringLiteral("deep-space")) {
            m_deepSpacePage = new DeepSpacePage(m_pages);
            m_pages->addWidget(m_deepSpacePage);
        } else if (destination.id == QStringLiteral("drivers")) {
            m_driversPage = new DriversPage(m_pages);
            m_pages->addWidget(m_driversPage);
        } else if (destination.id == QStringLiteral("flight-recorder")) {
            m_flightRecorderPage = new FlightRecorderPage(m_pages);
            m_pages->addWidget(m_flightRecorderPage);
        } else {
            m_pages->addWidget(new DestinationPage(destination.title,
                                                   destination.note,
                                                   destination.accent,
                                                   destination.iconKey,
                                                   m_pages));
        }
    }
}

void MainWindow::buildMenus()
{
    auto *appMenu = menuBar()->addMenu(QStringLiteral("&TaskManagerOG"));
    addMenuAction(appMenu, QStringLiteral("About TaskManagerOG by Don PELY"), {}, this, &MainWindow::showAbout);
    addMenuAction(appMenu, QStringLiteral("Settings…"), QKeySequence::Preferences, this, &MainWindow::openSettings);
    addMenuAction(appMenu, QStringLiteral("Check for Updates…"), {}, this, [this]() {
        checkForUpdates(true);
    });
    appMenu->addSeparator();
    addMenuAction(appMenu, QStringLiteral("Quit"), QKeySequence::Quit, qApp, &QApplication::quit);

    auto *viewMenu = menuBar()->addMenu(QStringLiteral("&View"));
    auto *goAction = viewMenu->addAction(QStringLiteral("Go to…"));
    goAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+K")));
    connect(goAction, &QAction::triggered, this, &MainWindow::openPalette);

    auto *themeMenu = viewMenu->addMenu(QStringLiteral("Theme"));
    m_themeGroup = new QActionGroup(this);
    m_themeGroup->setExclusive(true);
    for (const auto &theme : themes()) {
        auto *action = themeMenu->addAction(theme.name);
        action->setCheckable(true);
        action->setData(theme.id);
        action->setActionGroup(m_themeGroup);
        connect(action, &QAction::triggered, this, [this, id = theme.id]() {
            applyAppearance(id, m_textScale);
        });
    }

    auto *scaleMenu = viewMenu->addMenu(QStringLiteral("Text size"));
    m_scaleGroup = new QActionGroup(this);
    m_scaleGroup->setExclusive(true);
    for (int scale : {100, 125, 150, 175, 200}) {
        auto *action = scaleMenu->addAction(QStringLiteral("%1%").arg(scale));
        action->setCheckable(true);
        action->setData(scale);
        action->setActionGroup(m_scaleGroup);
        connect(action, &QAction::triggered, this, [this, scale]() {
            applyAppearance(m_themeId, scale);
        });
    }

    viewMenu->addSeparator();
    addMenuAction(viewMenu, QStringLiteral("Refresh now"), QKeySequence::Refresh, this, [this]() {
        sampleNow();
        statusBar()->showMessage(QStringLiteral("Sampled now."), 1500);
    });

    auto *helpMenu = menuBar()->addMenu(QStringLiteral("&Help"));
    addMenuAction(helpMenu, QStringLiteral("Project on GitHub"), {}, this, []() {
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/yourbossdonpely/tmog-taskmanager")));
    });
    addMenuAction(helpMenu, QStringLiteral("About Qt"), {}, qApp, []() {
        QMessageBox::aboutQt(qApp->activeWindow());
    });

#ifdef Q_OS_MACOS
    menuBar()->setNativeMenuBar(true);
#else
    menuBar()->setVisible(false);
#endif
}

void MainWindow::buildStatusBar()
{
    statusBar()->setFixedHeight(38);
    statusBar()->setSizeGripEnabled(false);

    m_statusDot = new QLabel(this);
    m_statusDot->setObjectName(QStringLiteral("StatusDot"));
    m_statusDot->setFixedSize(8, 8);
    m_statusDot->setStyleSheet(
        QStringLiteral("background-color: %1; border-radius: 4px;")
            .arg(themeById(QStringLiteral("dark")).textMuted.name()));

    m_statusLeft = new QLabel(QStringLiteral("Starting measurement providers…"), this);
    m_statusLeft->setObjectName(QStringLiteral("StatusText"));
    m_versionLabel = new QLabel(QStringLiteral("v") + tmog::version(), this);
    m_versionLabel->setObjectName(QStringLiteral("StatusText"));
    statusBar()->addWidget(m_versionLabel, 0);
    statusBar()->addWidget(m_statusDot, 0);
    statusBar()->addWidget(m_statusLeft, 1);
    // The bottom stats strip stays hidden; providers report in-page instead.
    statusBar()->hide();
}

void MainWindow::sampleNow()
{
    if (!m_summaryPage || !m_performancePage || !m_processesPage || !m_powerPage
        || !m_systemInfoPage || !m_startupPage || !m_connectionsPage
        || !m_benchmarksPage || !m_appHistoryPage || !m_usersPage
        || !m_servicesPage || !m_installedAppsPage || !m_flightRecorderPage) {
        return;
    }

    m_lastSnapshot = m_sampler.sample();
    m_hasSnapshot = true;
    m_summaryPage->apply(m_lastSnapshot);
    m_performancePage->apply(m_lastSnapshot);
    m_processesPage->apply(m_lastSnapshot);
    m_powerPage->apply(m_lastSnapshot);
    m_systemInfoPage->apply(m_lastSnapshot);
    m_startupPage->apply(m_lastSnapshot);
    m_connectionsPage->apply(m_lastSnapshot);
    m_benchmarksPage->apply(m_lastSnapshot);
    m_appHistoryPage->apply(m_lastSnapshot);
    m_usersPage->apply(m_lastSnapshot);
    m_servicesPage->apply(m_lastSnapshot);
    m_installedAppsPage->apply(m_lastSnapshot);
    m_flightRecorderPage->apply(m_lastSnapshot);
    updateProviderStatus(m_lastSnapshot);
}

void MainWindow::updateProviderStatus(const MetricsSnapshot &snapshot)
{
    if (!m_statusLeft) {
        return;
    }

    const Reading network =
        combineReadings(snapshot.networkDownPerSecond, snapshot.networkUpPerSecond);
    const bool anyDenied = snapshot.cpuPercent.state == Availability::Denied
        || snapshot.memoryPercent.state == Availability::Denied
        || snapshot.storagePercent.state == Availability::Denied
        || network.state == Availability::Denied
        || snapshot.processPressure.state == Availability::Denied;
    const bool anyUnavailable = snapshot.cpuPercent.state == Availability::Unavailable
        || snapshot.memoryPercent.state == Availability::Unavailable
        || snapshot.storagePercent.state == Availability::Unavailable
        || network.state == Availability::Unavailable
        || snapshot.processPressure.state == Availability::Unavailable;
    const bool anyPending = snapshot.cpuPercent.state == Availability::Pending
        || snapshot.memoryPercent.state == Availability::Pending
        || snapshot.storagePercent.state == Availability::Pending
        || network.state == Availability::Pending
        || snapshot.processPressure.state == Availability::Pending;

    const ThemeTokens &theme = themeById(m_themeId);
    QColor dot = theme.cpu;
    QString summary;
    if (anyDenied) {
        dot = theme.danger;
        summary = QStringLiteral("Restricted · a provider was denied");
    } else if (anyUnavailable) {
        dot = theme.energy;
        summary = QStringLiteral("Degraded · one or more providers unavailable");
    } else if (anyPending) {
        dot = theme.textMuted;
        summary = QStringLiteral("Sampling · collecting first deltas");
    } else {
        summary = QStringLiteral("Native providers healthy");
    }

    if (m_statusDot) {
        m_statusDot->setStyleSheet(
            QStringLiteral("background-color: %1; border-radius: 4px;").arg(dot.name()));
    }

    QString processes;
    if (snapshot.processCount > 0) {
        processes = QStringLiteral(" · %1 processes").arg(snapshot.processCount);
    }
    const QString cadence = m_refreshMs >= 1000 && m_refreshMs % 1000 == 0
        ? QStringLiteral("%1 s").arg(m_refreshMs / 1000)
        : QStringLiteral("%1 ms").arg(m_refreshMs);
    m_statusLeft->setText(QStringLiteral("%1%2 · %3 sampling")
                              .arg(summary, processes, cadence));
}

int MainWindow::destinationCount() const
{
    return m_destinations.size();
}

int MainWindow::currentDestination() const
{
    return m_pages != nullptr ? m_pages->currentIndex() : -1;
}

QWidget *MainWindow::currentPageWidget() const
{
    return m_pages != nullptr ? m_pages->currentWidget() : nullptr;
}

void MainWindow::showDestinationForVerification(int index)
{
    if (index < 0 || index >= m_destinations.size()) {
        return;
    }
    // The smoke run must not overwrite the user's last destination.
    navigateTo(index, false);
}

void MainWindow::navigateTo(int destinationIndex, bool persist)
{
    if (destinationIndex < 0 || destinationIndex >= m_destinations.size()) {
        return;
    }
    m_pages->setCurrentIndex(destinationIndex);
    updatePageHeader();

    for (int row = 0; row < m_nav->count(); ++row) {
        auto *item = m_nav->item(row);
        if (item->data(Qt::UserRole).toInt() == destinationIndex
            && (item->flags() & Qt::ItemIsEnabled)) {
            m_nav->setCurrentRow(row);
            break;
        }
    }

    if (persist) {
        m_settings.set(QStringLiteral("navigation/last_destination"),
                       m_destinations.at(destinationIndex).id);
        m_settings.save();
    }
}

void MainWindow::updatePageHeader()
{
    if (!m_pageTitle || !m_pageIcon || !m_pages) {
        return;
    }
    const int index = m_pages->currentIndex();
    if (index < 0 || index >= m_destinations.size()) {
        return;
    }
    const Destination &destination = m_destinations.at(index);
    m_pageTitle->setText(destination.title);
    m_pageIcon->setIconKey(destination.iconKey);
}

void MainWindow::openPalette()
{
    QStringList entries;
    for (const auto &destination : m_destinations) {
        entries.append(destination.title);
    }

    CommandPalette palette(entries, this);
    if (palette.exec() == QDialog::Accepted) {
        navigateTo(palette.selectedIndex());
    }
}

void MainWindow::openSettings()
{
    SettingsDialog dialog(m_themeId,
                          m_textScale,
                          m_settings.getBool(QStringLiteral("updates/auto_check"), true),
                          this);
    if (dialog.exec() == QDialog::Accepted) {
        m_settings.set(QStringLiteral("updates/auto_check"), dialog.selectedAutoCheck());
        m_settings.save();
        applyAppearance(dialog.selectedTheme(), dialog.selectedTextScale());
    }
}

void MainWindow::checkForUpdates(bool manual)
{
    if (m_updateBusy) {
        if (manual) {
            QMessageBox::information(this,
                                     QStringLiteral("Updates"),
                                     QStringLiteral("An update check is already running."));
        }
        return;
    }
    if (m_network == nullptr) {
        return;
    }
    m_updateBusy = true;
    QNetworkRequest request{QUrl(QStringLiteral(
        "https://api.github.com/repos/yourbossdonpely/tmog-taskmanager/releases?per_page=10"))};
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("TaskManagerOG-Updater"));
    request.setRawHeader("Accept", "application/vnd.github+json");
    QNetworkReply *reply = m_network->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, manual]() {
        reply->deleteLater();
        m_updateBusy = false;
        if (reply->error() != QNetworkReply::NoError) {
            if (manual) {
                QMessageBox::warning(
                    this,
                    QStringLiteral("Update check failed"),
                    QStringLiteral("Couldn't check for updates.\n%1").arg(reply->errorString()));
            }
            return;
        }
        const QJsonDocument document = QJsonDocument::fromJson(reply->readAll());
        if (!document.isArray()) {
            if (manual) {
                QMessageBox::warning(this,
                                     QStringLiteral("Update check failed"),
                                     QStringLiteral("The release list was malformed."));
            }
            return;
        }
        QString bestTag;
        QString manifestUrl;
        for (const QJsonValue &value : document.array()) {
            const QJsonObject release = value.toObject();
            const QString tag = release.value(QStringLiteral("tag_name")).toString();
            if (tag.isEmpty() || compareVersions(tag, tmog::version()) <= 0) {
                continue;
            }
            if (!bestTag.isEmpty() && compareVersions(tag, bestTag) <= 0) {
                continue;
            }
            QString found;
            for (const QJsonValue &assetValue :
                 release.value(QStringLiteral("assets")).toArray()) {
                const QJsonObject asset = assetValue.toObject();
                if (asset.value(QStringLiteral("name")).toString()
                    == QStringLiteral("latest.json")) {
                    found = asset.value(QStringLiteral("browser_download_url")).toString();
                }
            }
            if (!found.isEmpty()) {
                bestTag = tag;
                manifestUrl = found;
            }
        }
        if (bestTag.isEmpty()) {
            if (manual) {
                QMessageBox::information(
                    this,
                    QStringLiteral("Updates"),
                    QStringLiteral("You're up to date (v%1).").arg(tmog::version()));
            }
            return;
        }
        m_updateBusy = true;
        QNetworkRequest manifestRequest{QUrl(manifestUrl)};
        manifestRequest.setHeader(QNetworkRequest::UserAgentHeader,
                                  QStringLiteral("TaskManagerOG-Updater"));
        QNetworkReply *manifestReply = m_network->get(manifestRequest);
        connect(manifestReply, &QNetworkReply::finished, this, [this, manifestReply, manual]() {
            manifestReply->deleteLater();
            m_updateBusy = false;
            if (manifestReply->error() != QNetworkReply::NoError) {
                if (manual) {
                    QMessageBox::warning(this,
                                         QStringLiteral("Update check failed"),
                                         manifestReply->errorString());
                }
                return;
            }
            const auto manifest = parseUpdateManifest(manifestReply->readAll());
            if (!manifest.has_value()
                || compareVersions(manifest->version, tmog::version()) <= 0) {
                if (manual) {
                    QMessageBox::information(
                        this,
                        QStringLiteral("Updates"),
                        QStringLiteral("You're up to date (v%1).").arg(tmog::version()));
                }
                return;
            }
            offerUpdate(*manifest);
        });
    });
}

void MainWindow::offerUpdate(const tmog::UpdateManifest &manifest)
{
    const auto asset = chooseUpdateAsset(manifest, updatePlatformKey());
    QMessageBox box(this);
    box.setWindowTitle(QStringLiteral("Update available"));
    box.setText(QStringLiteral("Version %1 is available. You have %2.")
                    .arg(manifest.version, tmog::version()));
    box.setInformativeText(asset.has_value()
                               ? QStringLiteral("Download %1 (%2)? Its SHA-256 checksum from the release manifest is verified before anything installs.")
                                     .arg(asset->name, tmog::formatBytes(static_cast<quint64>(asset->size)))
                               : QStringLiteral("No downloadable asset for this platform in this release."));
    auto *downloadButton = box.addButton(asset.has_value() ? QStringLiteral("Download & install")
                                                           : QStringLiteral("View releases"),
                                         QMessageBox::AcceptRole);
    box.addButton(QStringLiteral("Later"), QMessageBox::RejectRole);
    box.exec();
    if (box.clickedButton() != downloadButton) {
        return;
    }
    if (asset.has_value()) {
        downloadUpdate(*asset);
    } else {
        QDesktopServices::openUrl(
            QUrl(QStringLiteral("https://github.com/yourbossdonpely/tmog-taskmanager/releases/tag/")
                 + manifest.tag));
    }
}

void MainWindow::downloadUpdate(const tmog::UpdateAsset &asset)
{
    const QString path = QStandardPaths::writableLocation(QStandardPaths::TempLocation)
        + QLatin1Char('/') + asset.name;
    QFile::remove(path);
    auto *progress = new QProgressDialog(QStringLiteral("Downloading %1…").arg(asset.name),
                                         QStringLiteral("Cancel"), 0, 100, this);
    progress->setWindowTitle(QStringLiteral("Update"));
    progress->setMinimumDuration(0);
    QNetworkRequest request{QUrl(asset.url)};
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("TaskManagerOG-Updater"));
    QNetworkReply *reply = m_network->get(request);
    connect(progress, &QProgressDialog::canceled, this, [reply, path]() {
        reply->abort();
        QFile::remove(path);
    });
    connect(reply, &QNetworkReply::downloadProgress, this,
            [progress](qint64 received, qint64 total) {
                if (total > 0) {
                    progress->setMaximum(100);
                    progress->setValue(static_cast<int>(received * 100 / total));
                }
            });
    connect(reply, &QNetworkReply::finished, this, [this, reply, progress, path, asset]() {
        progress->deleteLater();
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            QFile::remove(path);
            QMessageBox::warning(this,
                                 QStringLiteral("Update download failed"),
                                 reply->errorString());
            return;
        }
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            QMessageBox::warning(this,
                                 QStringLiteral("Update download failed"),
                                 QStringLiteral("The downloaded file could not be read back."));
            return;
        }
        const QString digest =
            QString::fromLatin1(QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256)
                                    .toHex());
        file.close();
        if (digest.compare(asset.sha256, Qt::CaseInsensitive) != 0) {
            QFile::remove(path);
            QMessageBox::warning(
                this,
                QStringLiteral("Update verification failed"),
                QStringLiteral("The downloaded file's checksum doesn't match the release manifest. Nothing was installed."));
            return;
        }
        installDownloadedUpdate(path, asset);
    });
    reply->setParent(progress);
    connect(reply, &QNetworkReply::errorOccurred, [progress](QNetworkReply::NetworkError) {
        progress->setValue(progress->maximum());
    });
    // Save the body to disk as it arrives instead of buffering the installer.
    connect(reply, &QNetworkReply::readyRead, [reply, path]() {
        QFile file(path);
        if (file.open(QIODevice::WriteOnly | QIODevice::Append)) {
            file.write(reply->readAll());
        }
    });
}

void MainWindow::installDownloadedUpdate(const QString &path, const tmog::UpdateAsset &asset)
{
#ifdef Q_OS_WIN
    if (asset.name.endsWith(QStringLiteral(".exe"))) {
        QProcess::startDetached(path, {QStringLiteral("/VERYSILENT"),
                                       QStringLiteral("/SUPPRESSMSGBOXES"),
                                       QStringLiteral("/NORESTART")});
        QTimer::singleShot(800, qApp, &QApplication::quit);
        return;
    }
    if (asset.name.endsWith(QStringLiteral(".msi"))) {
        QProcess::startDetached(QStringLiteral("msiexec"),
                                {QStringLiteral("/i"), path, QStringLiteral("/passive")});
        QTimer::singleShot(800, qApp, &QApplication::quit);
        return;
    }
#endif
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
    const QString selfImage = qEnvironmentVariable("APPIMAGE");
    if (asset.name.endsWith(QStringLiteral(".AppImage")) && !selfImage.isEmpty()) {
        const QString staged = selfImage + QStringLiteral(".new");
        QFile::remove(staged);
        if (QFile::copy(path, staged)) {
            QFile::setPermissions(staged, QFileInfo(path).permissions());
            if (QFile::remove(selfImage) && QFile::rename(staged, selfImage)) {
                QMessageBox::information(
                    this,
                    QStringLiteral("Update installed"),
                    QStringLiteral("The AppImage was replaced in place. Restart the app to finish updating."));
                return;
            }
        }
    }
#endif
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
#if defined(Q_OS_MACOS)
    QMessageBox::information(
        this,
        QStringLiteral("Update downloaded"),
        QStringLiteral("Open the DMG and drag TaskManagerOG to Applications, then relaunch the app."));
#elif defined(Q_OS_WIN)
    QMessageBox::information(
        this,
        QStringLiteral("Update downloaded"),
        QStringLiteral("The portable archive was downloaded and opened. Extract it and run the new build."));
#else
    QMessageBox::information(
        this,
        QStringLiteral("Update downloaded"),
        QStringLiteral("The package was downloaded and opened. Finish installing with your package manager, then relaunch."));
#endif
}

void MainWindow::showAbout()
{
    QMessageBox box(this);
    box.setWindowTitle(QStringLiteral("About"));
    box.setTextFormat(Qt::PlainText);
    box.setText(tmog::productName() + QStringLiteral("\nVersion ") + tmog::version());
    box.setInformativeText(
        QStringLiteral("A native, privacy-first task manager for Windows, macOS and Linux.\n\n"
                       "Measured, never invented. MIT licensed.\n"
                       "Not affiliated with Dave Plummer or Plummers' Software LLC."));
    box.setStandardButtons(QMessageBox::Ok);
    box.exec();
}

void MainWindow::paintEvent(QPaintEvent *event)
{
    QMainWindow::paintEvent(event);
#ifdef Q_OS_WIN
    // Rounded window panel over the translucent frame; children paint after.
    const ThemeTokens &theme = themeById(m_themeId);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRectF rect = QRectF(this->rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const qreal radius = isMaximized() ? 0.0 : 18.0;
    QPainterPath rounded;
    rounded.addRoundedRect(rect, radius, radius);
    QLinearGradient grad(QPointF(rect.left(), rect.top()),
                         QPointF(rect.left() + rect.width() * 0.75, rect.bottom()));
    grad.setColorAt(0.0, theme.dark ? theme.surface.lighter(118) : theme.surface.lighter(105));
    grad.setColorAt(1.0, theme.dark ? theme.surface.darker(112) : theme.surface.darker(104));
    painter.fillPath(rounded, grad);
    const QColor edge = theme.dark ? QColor(255, 255, 255, 36) : QColor(0, 0, 0, 24);
    painter.setPen(QPen(edge, 1.0));
    painter.setBrush(Qt::NoBrush);
    painter.strokePath(rounded, QPen(edge, 1.0));
#endif
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    m_settings.set(QStringLiteral("window/geometry"),
                   QString::fromLatin1(saveGeometry().toBase64()));
    m_settings.save();
    QMainWindow::closeEvent(event);
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
#ifdef Q_OS_WIN
    if ((event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseMove)
        && !isMaximized()) {
        auto *widget = qobject_cast<QWidget *>(watched);
        if (widget != nullptr && widget->window() == this) {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            const QPoint pos = mouse->globalPosition().toPoint();
            const QRect frame = frameGeometry();
            Qt::Edges edges;
            if (pos.x() - frame.left() < 8) {
                edges |= Qt::LeftEdge;
            }
            if (frame.right() - pos.x() < 8) {
                edges |= Qt::RightEdge;
            }
            if (pos.y() - frame.top() < 8) {
                edges |= Qt::TopEdge;
            }
            if (frame.bottom() - pos.y() < 8) {
                edges |= Qt::BottomEdge;
            }
            if (event->type() == QEvent::MouseButtonPress
                && mouse->button() == Qt::LeftButton && edges != Qt::Edges()
                && windowHandle() != nullptr) {
                windowHandle()->startSystemResize(edges);
                m_edgeCursor = false;
                return true;
            }
            if (event->type() == QEvent::MouseMove && mouse->buttons() == Qt::NoButton) {
                if (edges != Qt::Edges()) {
                    Qt::CursorShape shape = Qt::SizeHorCursor;
                    if (edges.testFlag(Qt::TopEdge) || edges.testFlag(Qt::BottomEdge)) {
                        shape = (edges.testFlag(Qt::LeftEdge) == edges.testFlag(Qt::RightEdge))
                            ? Qt::SizeVerCursor
                            : (edges.testFlag(Qt::TopEdge) != edges.testFlag(Qt::LeftEdge)
                                   ? Qt::SizeBDiagCursor
                                   : Qt::SizeFDiagCursor);
                    }
                    setCursor(shape);
                    m_edgeCursor = true;
                } else if (m_edgeCursor) {
                    unsetCursor();
                    m_edgeCursor = false;
                }
            }
        }
    }
#endif
    if (m_pageHeader != nullptr) {
        if (auto *widget = qobject_cast<QWidget *>(watched);
            widget == m_pageHeader && widget != nullptr) {
            if (event->type() == QEvent::MouseButtonPress
                && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton
                && windowHandle() != nullptr) {
                windowHandle()->startSystemMove();
                return true;
            }
            if (event->type() == QEvent::MouseButtonDblClick) {
                if (isMaximized()) {
                    showNormal();
                } else {
                    showMaximized();
                }
                return true;
            }
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    fitNavigation();
    // The rail viewport settles after this event; refit once layout is done.
    QTimer::singleShot(0, this, [this]() { fitNavigation(); });
}

void MainWindow::fitNavigation()
{
    if (!m_nav || !m_navDelegate) {
        return;
    }
    const int available = m_nav->viewport()->height();
    if (available <= 0) {
        return;
    }
    int headers = 0;
    QString currentGroup;
    for (const Destination &destination : m_destinations) {
        if (destination.group != currentGroup) {
            currentGroup = destination.group;
            ++headers;
        }
    }
    const int pitch = navDestinationPitch(available,
                                          static_cast<int>(m_destinations.size()),
                                          headers,
                                          m_textScale);
    const int headerPitch = navHeaderPitch(pitch, m_textScale);
    if (pitch == m_navPitch && headerPitch == m_navHeaderPitch) {
        return;
    }
    m_navPitch = pitch;
    m_navHeaderPitch = headerPitch;
    m_navDelegate->setPitch(pitch, headerPitch);
    if (m_nav->model()) {
        m_nav->model()->layoutChanged();
    }
    m_nav->viewport()->update();
}

void MainWindow::applyAppearance(const QString &themeId, int textScalePercent)
{
    m_themeId = themeById(themeId).id;
    m_textScale = qBound(100, textScalePercent, 200);

    ui::apply(*qApp, m_themeId, m_textScale);
    m_settings.set(QStringLiteral("appearance/theme"), m_themeId);
    m_settings.set(QStringLiteral("appearance/text_scale"), m_textScale);
    m_settings.save();

    if (m_sidebar) {
        m_sidebar->setFixedWidth(qBound(262, 262 + (m_textScale - 100) * 2, 520));
    }
    fitNavigation();

    const ThemeTokens &activeTheme = themeById(m_themeId);
    if (m_navDelegate) {
        m_navDelegate->setTheme(activeTheme, m_textScale);
        m_navDelegate->setAnimated(!m_settings.getBool(QStringLiteral("appearance/reduced_motion")));
    }
    if (m_pageIcon) {
        m_pageIcon->setColor(activeTheme.textMuted);
    }
    if (m_menuButton) {
        m_menuButton->setIcon(makeLineIcon(QStringLiteral("menu"), activeTheme.textMuted));
    }
    if (m_themeButton) {
        m_themeButton->setIcon(makeLineIcon(QStringLiteral("colors"), activeTheme.textMuted));
    }
    for (QPushButton *button : findChildren<QPushButton *>(QStringLiteral("FooterButton"))) {
        button->setIcon(makeLineIcon(button->property("iconKey").toString(),
                                     activeTheme.textMuted));
    }
    if (m_summaryPage) {
        m_summaryPage->setTheme(activeTheme);
    }
    if (m_performancePage) {
        m_performancePage->setTheme(activeTheme);
    }
    if (m_processesPage) {
        m_processesPage->setTheme(activeTheme);
    }
    if (m_powerPage) {
        m_powerPage->setTheme(activeTheme);
    }
    if (m_systemInfoPage) {
        m_systemInfoPage->setTheme(activeTheme);
    }
    if (m_startupPage) {
        m_startupPage->setTheme(activeTheme);
    }
    if (m_connectionsPage) {
        m_connectionsPage->setTheme(activeTheme);
    }
    if (m_benchmarksPage) {
        m_benchmarksPage->setTheme(activeTheme);
    }
    if (m_appHistoryPage) {
        m_appHistoryPage->setTheme(activeTheme);
    }
    if (m_usersPage) {
        m_usersPage->setTheme(activeTheme);
    }
    if (m_servicesPage) {
        m_servicesPage->setTheme(activeTheme);
    }
    if (m_installedAppsPage) {
        m_installedAppsPage->setTheme(activeTheme);
    }
    if (m_deepSpacePage) {
        m_deepSpacePage->setTheme(activeTheme);
    }
    if (m_driversPage) {
        m_driversPage->setTheme(activeTheme);
    }
    if (m_flightRecorderPage) {
        m_flightRecorderPage->setTheme(activeTheme);
    }
    // At very large text the one-screen budgets cannot hold; scrolling beats
    // unreachable clipped content there. At normal scales pages never scroll.
    const bool scrollEnabled = m_textScale >= 150;
    if (m_summaryPage) {
        m_summaryPage->setScrollEnabled(scrollEnabled);
    }
    if (m_performancePage) {
        m_performancePage->setScrollEnabled(scrollEnabled);
    }
    if (m_powerPage) {
        m_powerPage->setScrollEnabled(scrollEnabled);
    }
    if (m_systemInfoPage) {
        m_systemInfoPage->setScrollEnabled(scrollEnabled);
    }
    if (m_nav) {
        m_nav->setVerticalScrollBarPolicy(scrollEnabled ? Qt::ScrollBarAsNeeded
                                                        : Qt::ScrollBarAlwaysOff);
    }
    if (m_pageHeader) {
        m_pageHeader->setFixedHeight(64 * m_textScale / 100);
    }
    if (m_statusLeft) {
        if (m_hasSnapshot) {
            updateProviderStatus(m_lastSnapshot);
        } else {
            m_statusLeft->setText(QStringLiteral("Starting measurement providers…"));
        }
    }
    updateThemeChecks();
}

void MainWindow::updateThemeChecks()
{
    if (m_themeGroup) {
        for (auto *action : m_themeGroup->actions()) {
            action->setChecked(action->data().toString() == m_themeId);
        }
    }
    if (m_scaleGroup) {
        for (auto *action : m_scaleGroup->actions()) {
            action->setChecked(action->data().toInt() == m_textScale);
        }
    }
}

} // namespace tmog::ui
