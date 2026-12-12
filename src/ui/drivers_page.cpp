#include "ui/drivers_page.h"

#include "core/metrics.h"

#include <QAction>
#include <QClipboard>
#include <QFileDialog>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMetaObject>
#include <QPushButton>
#include <QTabWidget>
#include <QThread>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

namespace tmog::ui {

namespace {

QTreeWidget *makeTree(QWidget *parent, const QStringList &headers)
{
    auto *tree = new QTreeWidget(parent);
    tree->setObjectName(QStringLiteral("ProcessTree"));
    tree->setColumnCount(headers.size());
    tree->setHeaderLabels(headers);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int i = 1; i < headers.size(); ++i) {
        tree->header()->setSectionResizeMode(i, QHeaderView::ResizeToContents);
    }
    tree->setSortingEnabled(true); tree->header()->setSortIndicatorShown(false); tree->header()->setSortIndicatorShown(false);
    tree->sortByColumn(0, Qt::AscendingOrder);
    tree->setSelectionBehavior(QAbstractItemView::SelectRows);
    tree->setSelectionMode(QAbstractItemView::SingleSelection);
    tree->setContextMenuPolicy(Qt::CustomContextMenu);
    tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tree->setRootIsDecorated(false);
    return tree;
}

QString dashIfEmpty(const QString &value)
{
    return value.isEmpty() ? QStringLiteral("—") : value;
}

} // namespace

DriversPage::DriversPage(QWidget *parent)
    : QWidget(parent)
    , m_theme(themeById(QStringLiteral("dark")))
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(22, 0, 16, 18);
    outer->setSpacing(12);

    auto *toolbar = new QHBoxLayout();
    toolbar->setSpacing(10);
    m_filter = new QLineEdit(this);
    m_filter->setPlaceholderText(QStringLiteral("Filter by name, publisher, state or path"));
    m_filter->setClearButtonEnabled(true);
    toolbar->addWidget(m_filter, 1);
    m_counts = new QLabel(QStringLiteral("No inventory yet"), this);
    m_counts->setObjectName(QStringLiteral("MetricDetail"));
    toolbar->addWidget(m_counts);
    m_wuButton = new QPushButton(QStringLiteral("Check for updates"), this);
    m_wuButton->setObjectName(QStringLiteral("ToolbarButton"));
    m_wuButton->setToolTip(
        QStringLiteral("Ask Windows Update which driver updates it offers (online, can take a minute)"));
    m_wuButton->setEnabled(false);
    toolbar->addWidget(m_wuButton);
    m_refreshButton = new QPushButton(QStringLiteral("Refresh"), this);
    m_refreshButton->setObjectName(QStringLiteral("ToolbarButton"));
    toolbar->addWidget(m_refreshButton);
    outer->addLayout(toolbar);

    m_tabs = new QTabWidget(this);
    m_tree = makeTree(m_tabs,
                      {QStringLiteral("Driver"),
                       QStringLiteral("Version"),
                       QStringLiteral("Publisher"),
                       QStringLiteral("State"),
                       QStringLiteral("Start"),
                       QStringLiteral("Signature")});
    m_tree->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_tabs->addTab(m_tree, QStringLiteral("Services"));
    m_devicesTree = makeTree(m_tabs,
                             {QStringLiteral("Device"),
                              QStringLiteral("Class"),
                              QStringLiteral("Status"),
                              QStringLiteral("Provider"),
                              QStringLiteral("Version"),
                              QStringLiteral("Date"),
                              QStringLiteral("WU update")});
    m_tabs->addTab(m_devicesTree, QStringLiteral("Devices"));
    outer->addWidget(m_tabs, 1);

    auto *detail = new QFrame(this);
    detail->setObjectName(QStringLiteral("Card"));
    auto *detailLayout = new QVBoxLayout(detail);
    detailLayout->setContentsMargins(18, 12, 18, 12);
    detailLayout->setSpacing(4);
    m_detailTitle = new QLabel(QStringLiteral("Selected driver"), detail);
    m_detailTitle->setObjectName(QStringLiteral("SignalLabel"));
    detailLayout->addWidget(m_detailTitle);
    m_detail = new QLabel(QStringLiteral("Refresh to read the driver inventory."), detail);
    m_detail->setWordWrap(true);
    m_detail->setTextInteractionFlags(Qt::TextSelectableByMouse);
    detailLayout->addWidget(m_detail);
    outer->addWidget(detail);

    connect(m_refreshButton, &QPushButton::clicked, this, &DriversPage::refresh);
    connect(m_wuButton, &QPushButton::clicked, this, &DriversPage::checkForUpdates);
    connect(m_filter, &QLineEdit::textChanged, this, [this]() { applyFilter(); });
    connect(m_tree, &QTreeWidget::itemSelectionChanged, this, [this]() { refreshDetail(); });
    connect(m_devicesTree, &QTreeWidget::itemSelectionChanged, this, [this]() { refreshDetail(); });
    connect(m_tree, &QWidget::customContextMenuRequested, this, &DriversPage::showContextMenu);
    connect(m_devicesTree, &QWidget::customContextMenuRequested, this, &DriversPage::showContextMenu);
    connect(m_tabs, &QTabWidget::currentChanged, this, [this]() {
        m_detailTitle->setText(m_tabs->currentIndex() == kDevicesTab
                                   ? QStringLiteral("Selected device")
                                   : QStringLiteral("Selected driver"));
        applyFilter();
        refreshDetail();
        updateButtons();
    });
}

DriversPage::~DriversPage()
{
    if (m_thread != nullptr) {
        m_thread->wait(20000);
    }
}

void DriversPage::setTheme(const ThemeTokens &theme)
{
    m_theme = theme;
}

void DriversPage::runWorker(const QString &busyText, const std::function<void()> &work)
{
    m_counts->setText(busyText);
    m_thread = QThread::create(work);
    connect(m_thread, &QThread::finished, this, [this]() {
        if (m_thread != nullptr) {
            m_thread->deleteLater();
            m_thread = nullptr;
        }
        updateButtons();
    });
    m_thread->start();
    updateButtons();
}

void DriversPage::refresh()
{
    if (m_thread != nullptr) {
        return;
    }
    if (m_tabs->currentIndex() == kDevicesTab) {
        runWorker(QStringLiteral("Reading devices…"), [this]() {
            QString error;
            const QVector<PnpDeviceInfo> devices = enumeratePnpDevices(error);
            QMetaObject::invokeMethod(
                this,
                [this, devices, error]() { showDevices(devices, error); },
                Qt::QueuedConnection);
        });
        return;
    }
    runWorker(QStringLiteral("Reading drivers…"), [this]() {
        QString error;
        const QVector<DriverInfo> drivers = enumerateDrivers(error);
        QMetaObject::invokeMethod(
            this,
            [this, drivers, error]() { showDrivers(drivers, error); },
            Qt::QueuedConnection);
    });
}

void DriversPage::checkForUpdates()
{
    if (m_thread != nullptr || m_devices.isEmpty()) {
        return;
    }
    runWorker(QStringLiteral("Checking Windows Update…"), [this]() {
        QString error;
        const QVector<WuDriverOffer> offers = queryWuDriverOffers(error);
        QMetaObject::invokeMethod(
            this,
            [this, offers, error]() { showWuOffers(offers, error); },
            Qt::QueuedConnection);
    });
}

void DriversPage::showDrivers(const QVector<DriverInfo> &drivers, const QString &error)
{
    m_drivers = drivers;
    m_error = error;
    m_tree->setSortingEnabled(false);
    m_tree->clear();
    for (const DriverInfo &driver : drivers) {
        auto *item = new QTreeWidgetItem();
        item->setText(0, driver.name);
        item->setText(1, dashIfEmpty(driver.version));
        item->setText(2, dashIfEmpty(driver.publisher));
        item->setText(3, driver.state);
        item->setText(4, driver.startType);
        item->setText(5, dashIfEmpty(driver.signature));
        item->setData(0, Qt::UserRole, driver.name);
        m_tree->addTopLevelItem(item);
    }
    m_tree->setSortingEnabled(true); m_tree->header()->setSortIndicatorShown(false);
    m_tree->sortByColumn(0, Qt::AscendingOrder);
    applyFilter();
    refreshDetail();
}

void DriversPage::showDevices(const QVector<PnpDeviceInfo> &devices, const QString &error)
{
    m_devices = devices;
    m_devicesError = error;
    // A fresh inventory invalidates row indices, so any previous WU check is
    // dropped and the column returns to dashes until the next check.
    m_wuOffers.clear();
    m_wuMatch.clear();
    m_wuError.clear();
    m_wuChecked = false;
    m_devicesTree->setSortingEnabled(false);
    m_devicesTree->clear();
    for (int row = 0; row < devices.size(); ++row) {
        const PnpDeviceInfo &device = devices.at(row);
        auto *item = new QTreeWidgetItem();
        item->setText(0, dashIfEmpty(device.name));
        item->setText(1, dashIfEmpty(pnpClassLabel(device.className)));
        item->setText(2, dashIfEmpty(device.status));
        item->setText(3, dashIfEmpty(device.provider));
        item->setText(4, dashIfEmpty(device.version));
        item->setText(5, dashIfEmpty(device.date));
        item->setText(6, QStringLiteral("—"));
        item->setData(0, Qt::UserRole, row);
        m_devicesTree->addTopLevelItem(item);
    }
    m_devicesTree->setSortingEnabled(true); m_devicesTree->header()->setSortIndicatorShown(false);
    // Problems first: Error collates before OK and Unknown, and rows sharing
    // a status keep the provider's name order under the tree's stable sort.
    m_devicesTree->sortByColumn(2, Qt::AscendingOrder);
    applyFilter();
    refreshDetail();
}

void DriversPage::showWuOffers(const QVector<WuDriverOffer> &offers, const QString &error)
{
    m_wuOffers = offers;
    m_wuError = error;
    m_wuChecked = true;
    m_wuMatch = matchWuOffers(m_devices, offers);
    for (int i = 0; i < m_devicesTree->topLevelItemCount(); ++i) {
        QTreeWidgetItem *item = m_devicesTree->topLevelItem(i);
        item->setText(6, deviceUpdateText(item->data(0, Qt::UserRole).toInt()));
    }
    applyFilter();
    refreshDetail();
}

const WuDriverOffer *DriversPage::matchedOffer(int row) const
{
    if (!m_wuChecked || !m_wuError.isEmpty()) {
        return nullptr;
    }
    if (row < 0 || row >= m_wuMatch.size() || row >= m_devices.size()) {
        return nullptr;
    }
    const int offer = m_wuMatch.at(row);
    if (offer < 0 || offer >= m_wuOffers.size()) {
        return nullptr;
    }
    return &m_wuOffers.at(offer);
}

QString DriversPage::deviceUpdateText(int row) const
{
    const WuDriverOffer *offer = matchedOffer(row);
    if (offer == nullptr || row < 0 || row >= m_devices.size()) {
        return QStringLiteral("—");
    }
    return wuOfferState(m_devices.at(row), *offer);
}

QTreeWidget *DriversPage::activeTree() const
{
    return m_tabs->currentIndex() == kDevicesTab ? m_devicesTree : m_tree;
}

void DriversPage::applyFilter()
{
    QTreeWidget *tree = activeTree();
    const QString needle = m_filter->text().trimmed();
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem *item = tree->topLevelItem(i);
        bool match = needle.isEmpty();
        if (!match) {
            for (int column = 0; column < tree->columnCount() && !match; ++column) {
                match = item->text(column).contains(needle, Qt::CaseInsensitive);
            }
        }
        item->setHidden(!match);
    }
    updateCounts();
}

void DriversPage::updateCounts()
{
    const QTreeWidget *tree = activeTree();
    int visible = 0;
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        if (!tree->topLevelItem(i)->isHidden()) {
            ++visible;
        }
    }
    if (m_tabs->currentIndex() == kDevicesTab) {
        if (!m_devicesError.isEmpty()) {
            m_counts->setText(m_devicesError);
            return;
        }
        if (m_devices.isEmpty()) {
            m_counts->setText(QStringLiteral("No inventory yet"));
            return;
        }
        QString text =
            QStringLiteral("%1 of %2 devices").arg(visible).arg(m_devices.size());
        if (m_wuChecked) {
            if (!m_wuError.isEmpty()) {
                text += QStringLiteral(" · WU check failed");
            } else {
                int available = 0;
                int older = 0;
                for (int row = 0; row < m_devices.size(); ++row) {
                    const WuDriverOffer *offer = matchedOffer(row);
                    if (offer == nullptr) {
                        continue;
                    }
                    if (wuOfferState(m_devices.at(row), *offer)
                        == QStringLiteral("Available")) {
                        ++available;
                    } else {
                        ++older;
                    }
                }
                if (available + older == 0) {
                    text += QStringLiteral(" · no WU offers");
                } else {
                    text += QStringLiteral(" · %1 available").arg(available);
                    if (older > 0) {
                        text += QStringLiteral(", %1 older").arg(older);
                    }
                }
            }
        }
        m_counts->setText(text);
        return;
    }
    if (!m_error.isEmpty()) {
        m_counts->setText(m_error);
        return;
    }
    if (m_drivers.isEmpty()) {
        m_counts->setText(QStringLiteral("No inventory yet"));
        return;
    }
    m_counts->setText(QStringLiteral("%1 of %2 drivers").arg(visible).arg(m_drivers.size()));
}

void DriversPage::updateButtons()
{
    const bool idle = m_thread == nullptr;
    m_refreshButton->setEnabled(idle);
    m_wuButton->setEnabled(idle && m_tabs->currentIndex() == kDevicesTab && !m_devices.isEmpty());
}

const DriverInfo *DriversPage::selectedDriver() const
{
    const QTreeWidgetItem *current = m_tree->currentItem();
    if (current == nullptr) {
        return nullptr;
    }
    const QString name = current->data(0, Qt::UserRole).toString();
    for (const DriverInfo &driver : m_drivers) {
        if (driver.name == name) {
            return &driver;
        }
    }
    return nullptr;
}

const PnpDeviceInfo *DriversPage::selectedDevice() const
{
    const QTreeWidgetItem *current = m_devicesTree->currentItem();
    if (current == nullptr) {
        return nullptr;
    }
    const int row = current->data(0, Qt::UserRole).toInt();
    if (row < 0 || row >= m_devices.size()) {
        return nullptr;
    }
    return &m_devices.at(row);
}

void DriversPage::refreshDetail()
{
    if (m_tabs->currentIndex() == kDevicesTab) {
        refreshDeviceDetail();
        return;
    }
    const DriverInfo *driver = selectedDriver();
    if (driver == nullptr) {
        m_selectedName.clear();
        m_detail->setText(m_error.isEmpty()
                              ? QStringLiteral("Refresh to read the driver inventory.")
                              : m_error);
        return;
    }
    m_selectedName = driver->name;
    QString text = driver->displayName.isEmpty() ? driver->name : driver->displayName;
    if (!driver->path.isEmpty()) {
        text += QStringLiteral("\n%1").arg(driver->path);
    }
    if (!driver->detail.isEmpty()) {
        text += QStringLiteral("\n%1").arg(driver->detail);
    }
    if (!driver->signature.isEmpty()) {
        text += QStringLiteral("\nSignature: %1").arg(driver->signature);
    }
    m_detail->setText(text);
}

void DriversPage::refreshDeviceDetail()
{
    const PnpDeviceInfo *device = selectedDevice();
    if (device == nullptr) {
        m_selectedName.clear();
        m_detail->setText(m_devicesError.isEmpty()
                              ? QStringLiteral("Refresh to read the device inventory.")
                              : m_devicesError);
        return;
    }
    m_selectedName = device->name;
    QStringList lines;
    lines.append(device->name.isEmpty() ? device->instanceId : device->name);
    lines.append(QStringLiteral("%1 · %2")
                     .arg(dashIfEmpty(pnpClassLabel(device->className)), dashIfEmpty(device->status)));
    if (device->problem != 0) {
        lines.append(QStringLiteral("Problem code %1").arg(device->problem));
    }
    QStringList driverBits;
    if (!device->provider.isEmpty()) {
        driverBits.append(device->provider);
    }
    if (!device->version.isEmpty()) {
        driverBits.append(device->version);
    }
    if (!device->date.isEmpty()) {
        driverBits.append(device->date);
    }
    if (!driverBits.isEmpty()) {
        lines.append(driverBits.join(QStringLiteral(" · ")));
    }
    if (!device->inf.isEmpty()) {
        lines.append(device->inf);
    }
    if (!device->instanceId.isEmpty()) {
        lines.append(device->instanceId);
    }
    if (!device->hardwareIds.isEmpty()) {
        QString hwids = device->hardwareIds.mid(0, 3).join(QStringLiteral(", "));
        if (device->hardwareIds.size() > 3) {
            hwids += QStringLiteral(" (+%1 more)").arg(device->hardwareIds.size() - 3);
        }
        lines.append(hwids);
    }
    const QTreeWidgetItem *current = m_devicesTree->currentItem();
    const WuDriverOffer *offer =
        current != nullptr ? matchedOffer(current->data(0, Qt::UserRole).toInt()) : nullptr;
    if (offer != nullptr && !offer->title.isEmpty()) {
        QString update = QStringLiteral("WU: %1").arg(offer->title);
        if (!offer->date.isEmpty()) {
            update += QStringLiteral(" (%1)").arg(offer->date);
        }
        lines.append(update);
        if (deviceUpdateText(current->data(0, Qt::UserRole).toInt())
            == QStringLiteral("Older build")) {
            lines.append(QStringLiteral("Windows Update's build predates the installed driver."));
        }
    }
    m_detail->setText(lines.join(QLatin1Char('\n')));
}

void DriversPage::backUpDevice(const QString &name, const QString &inf)
{
    if (m_thread != nullptr || inf.isEmpty()) {
        return;
    }
    const QString dest = QFileDialog::getExistingDirectory(
        this, QStringLiteral("Back up %1").arg(name.isEmpty() ? inf : name));
    if (dest.isEmpty()) {
        return;
    }
    runWorker(QStringLiteral("Backing up %1…").arg(inf), [this, name, inf, dest]() {
        QString error;
        const DriverBackupResult result = backupDriverPackage(inf, dest, error);
        QMetaObject::invokeMethod(
            this,
            [this, name, result, error]() { showBackupResult(name, result, error); },
            Qt::QueuedConnection);
    });
}

void DriversPage::showBackupResult(const QString &name,
                                   const DriverBackupResult &result,
                                   const QString &error)
{
    if (!error.isEmpty()) {
        m_detail->setText(QStringLiteral("Backup of %1 failed: %2").arg(name, error));
    } else {
        m_detail->setText(QStringLiteral("Backed up %1: %2 files (%3)\n%4")
                              .arg(name,
                                   QString::number(result.fileCount),
                                   formatBytes(static_cast<quint64>(result.sizeBytes)),
                                   result.path));
    }
    updateCounts();
}

void DriversPage::showContextMenu(const QPoint &position)
{
    QTreeWidget *tree = qobject_cast<QTreeWidget *>(sender());
    if (tree == nullptr) {
        return;
    }
    QTreeWidgetItem *item = tree->itemAt(position);
    if (item == nullptr) {
        return;
    }
    tree->setCurrentItem(item);
    QMenu menu(this);
    if (tree == m_devicesTree) {
        QAction *copyName = menu.addAction(QStringLiteral("Copy device name"));
        QAction *copyId = menu.addAction(QStringLiteral("Copy instance ID"));
        const PnpDeviceInfo *device = selectedDevice();
        copyId->setEnabled(device != nullptr && !device->instanceId.isEmpty());
        QAction *backup = menu.addAction(QStringLiteral("Back up driver package…"));
        backup->setEnabled(device != nullptr && !device->inf.isEmpty() && m_thread == nullptr);
        QAction *chosen = menu.exec(tree->viewport()->mapToGlobal(position));
        if (chosen == copyName) {
            QGuiApplication::clipboard()->setText(item->text(0));
        } else if (chosen == copyId && device != nullptr) {
            QGuiApplication::clipboard()->setText(device->instanceId);
        } else if (chosen == backup && device != nullptr) {
            backUpDevice(device->name, device->inf);
        }
        return;
    }
    const DriverInfo *driver = selectedDriver();
    QAction *copyName = menu.addAction(QStringLiteral("Copy driver name"));
    QAction *copyPath = menu.addAction(QStringLiteral("Copy path"));
    copyPath->setEnabled(driver != nullptr && !driver->path.isEmpty());
    QAction *chosen = menu.exec(tree->viewport()->mapToGlobal(position));
    if (chosen == copyName) {
        QGuiApplication::clipboard()->setText(item->text(0));
    } else if (chosen == copyPath && driver != nullptr) {
        QGuiApplication::clipboard()->setText(driver->path);
    }
}

} // namespace tmog::ui
