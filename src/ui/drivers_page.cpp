#include "ui/drivers_page.h"

#include <QAction>
#include <QClipboard>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMetaObject>
#include <QPushButton>
#include <QThread>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

namespace tmog::ui {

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
    m_refreshButton = new QPushButton(QStringLiteral("Refresh"), this);
    m_refreshButton->setObjectName(QStringLiteral("ToolbarButton"));
    toolbar->addWidget(m_refreshButton);
    outer->addLayout(toolbar);

    m_tree = new QTreeWidget(this);
    m_tree->setObjectName(QStringLiteral("ProcessTree"));
    m_tree->setColumnCount(6);
    m_tree->setHeaderLabels({QStringLiteral("Driver"),
                             QStringLiteral("Version"),
                             QStringLiteral("Publisher"),
                             QStringLiteral("State"),
                             QStringLiteral("Start"),
                             QStringLiteral("Signature")});
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(5, QHeaderView::ResizeToContents);
    m_tree->setSortingEnabled(true);
    m_tree->sortByColumn(0, Qt::AscendingOrder);
    m_tree->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_tree->setRootIsDecorated(false);
    outer->addWidget(m_tree, 1);

    auto *detail = new QFrame(this);
    detail->setObjectName(QStringLiteral("Card"));
    auto *detailLayout = new QVBoxLayout(detail);
    detailLayout->setContentsMargins(18, 12, 18, 12);
    detailLayout->setSpacing(4);
    auto *detailTitle = new QLabel(QStringLiteral("Selected driver"), detail);
    detailTitle->setObjectName(QStringLiteral("SignalLabel"));
    detailLayout->addWidget(detailTitle);
    m_detail = new QLabel(QStringLiteral("Refresh to read the driver inventory."), detail);
    m_detail->setWordWrap(true);
    m_detail->setTextInteractionFlags(Qt::TextSelectableByMouse);
    detailLayout->addWidget(m_detail);
    outer->addWidget(detail);

    connect(m_refreshButton, &QPushButton::clicked, this, &DriversPage::refresh);
    connect(m_filter, &QLineEdit::textChanged, this, [this]() { applyFilter(); });
    connect(m_tree, &QTreeWidget::itemSelectionChanged, this, [this]() { refreshDetail(); });
    connect(m_tree, &QWidget::customContextMenuRequested, this, &DriversPage::showContextMenu);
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

void DriversPage::refresh()
{
    if (m_thread != nullptr) {
        return;
    }
    m_refreshButton->setEnabled(false);
    m_counts->setText(QStringLiteral("Reading drivers…"));
    m_thread = QThread::create([this]() {
        QString error;
        const QVector<DriverInfo> drivers = enumerateDrivers(error);
        QMetaObject::invokeMethod(
            this,
            [this, drivers, error]() { showDrivers(drivers, error); },
            Qt::QueuedConnection);
    });
    connect(m_thread, &QThread::finished, this, [this]() {
        if (m_thread != nullptr) {
            m_thread->deleteLater();
            m_thread = nullptr;
        }
        m_refreshButton->setEnabled(true);
    });
    m_thread->start();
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
        item->setText(1, driver.version.isEmpty() ? QStringLiteral("—") : driver.version);
        item->setText(2, driver.publisher.isEmpty() ? QStringLiteral("—") : driver.publisher);
        item->setText(3, driver.state);
        item->setText(4, driver.startType);
        item->setText(5, driver.signature.isEmpty() ? QStringLiteral("—") : driver.signature);
        item->setData(0, Qt::UserRole, driver.name);
        m_tree->addTopLevelItem(item);
    }
    m_tree->setSortingEnabled(true);
    m_tree->sortByColumn(0, Qt::AscendingOrder);
    applyFilter();
    refreshDetail();
}

void DriversPage::applyFilter()
{
    const QString needle = m_filter->text().trimmed();
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem *item = m_tree->topLevelItem(i);
        bool match = needle.isEmpty();
        if (!match) {
            for (int column = 0; column < m_tree->columnCount() && !match; ++column) {
                match = item->text(column).contains(needle, Qt::CaseInsensitive);
            }
        }
        item->setHidden(!match);
    }
    updateCounts();
}

void DriversPage::updateCounts()
{
    int visible = 0;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        if (!m_tree->topLevelItem(i)->isHidden()) {
            ++visible;
        }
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

void DriversPage::refreshDetail()
{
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

void DriversPage::showContextMenu(const QPoint &position)
{
    QTreeWidgetItem *item = m_tree->itemAt(position);
    if (item == nullptr) {
        return;
    }
    m_tree->setCurrentItem(item);
    const DriverInfo *driver = selectedDriver();
    QMenu menu(this);
    QAction *copyName = menu.addAction(QStringLiteral("Copy driver name"));
    QAction *copyPath = menu.addAction(QStringLiteral("Copy path"));
    copyPath->setEnabled(driver != nullptr && !driver->path.isEmpty());
    QAction *chosen = menu.exec(m_tree->viewport()->mapToGlobal(position));
    if (chosen == copyName) {
        QGuiApplication::clipboard()->setText(item->text(0));
    } else if (chosen == copyPath && driver != nullptr) {
        QGuiApplication::clipboard()->setText(driver->path);
    }
}

} // namespace tmog::ui
