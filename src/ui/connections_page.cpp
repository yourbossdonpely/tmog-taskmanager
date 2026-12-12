#include "ui/connections_page.h"

#include <QGuiApplication>
#include <QHBoxLayout>
#include <QClipboard>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

namespace tmog::ui {

ConnectionsPage::ConnectionsPage(QWidget *parent)
    : QWidget(parent)
    , m_theme(themeById(QStringLiteral("dark")))
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(22, 0, 16, 18);
    outer->setSpacing(12);

    auto *toolbar = new QHBoxLayout();
    toolbar->setSpacing(12);
    m_filter = new QLineEdit(this);
    m_filter->setPlaceholderText(QStringLiteral("Filter by address, port, state, or process"));
    m_filter->setClearButtonEnabled(true);
    toolbar->addWidget(m_filter, 1);
    m_counts = new QLabel(QStringLiteral("—"), this);
    m_counts->setObjectName(QStringLiteral("MetricDetail"));
    toolbar->addWidget(m_counts);
    outer->addLayout(toolbar);

    m_tree = new QTreeWidget(this);
    m_tree->setObjectName(QStringLiteral("ProcessTree"));
    m_tree->setColumnCount(5);
    m_tree->setHeaderLabels({QStringLiteral("Protocol"),
                             QStringLiteral("Local"),
                             QStringLiteral("Remote"),
                             QStringLiteral("State"),
                             QStringLiteral("Process")});
    m_tree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(4, QHeaderView::Stretch);
    m_tree->header()->setSortIndicatorShown(false);
    m_tree->setSortingEnabled(true); m_tree->header()->setSortIndicatorShown(false);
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
    auto *detailTitle = new QLabel(QStringLiteral("Selected connection"), detail);
    detailTitle->setObjectName(QStringLiteral("SignalLabel"));
    detailLayout->addWidget(detailTitle);
    m_detail = new QLabel(QStringLiteral("No connection selected"), detail);
    m_detail->setWordWrap(true);
    m_detail->setTextInteractionFlags(Qt::TextSelectableByMouse);
    detailLayout->addWidget(m_detail);
    outer->addWidget(detail);

    connect(m_filter, &QLineEdit::textChanged, this, [this]() { applyFilter(); });
    connect(m_tree, &QTreeWidget::itemSelectionChanged, this, [this]() {
        const QTreeWidgetItem *current = m_tree->currentItem();
        m_selectedKey = current ? current->data(0, Qt::UserRole).toString() : QString();
        refreshDetail();
    });
    connect(m_tree, &QWidget::customContextMenuRequested, this, &ConnectionsPage::showContextMenu);
}

void ConnectionsPage::apply(const MetricsSnapshot &snapshot)
{
    m_snapshot = snapshot;
    m_hasSnapshot = true;
    rebuildTable();
    refreshDetail();
}

void ConnectionsPage::setTheme(const ThemeTokens &theme)
{
    m_theme = theme;
}

namespace {

QString endpointText(const QString &address, quint16 port)
{
    if (address.isEmpty()) {
        return QStringLiteral("*");
    }
    if (address.contains(QLatin1Char(':'))) {
        return QStringLiteral("[%1]:%2").arg(address).arg(port);
    }
    return QStringLiteral("%1:%2").arg(address).arg(port);
}

QString connectionKey(const ConnectionInfo &connection)
{
    return QStringLiteral("%1|%2|%3|%4|%5|%6")
        .arg(connection.protocol,
             connection.localAddress,
             QString::number(connection.localPort),
             connection.remoteAddress,
             QString::number(connection.remotePort),
             QString::number(connection.pid));
}

} // namespace

void ConnectionsPage::rebuildTable()
{
    QHash<quint32, QString> processNames;
    for (const ProcessInfo &process : m_snapshot.processes) {
        processNames.insert(process.pid, process.name);
    }
    m_tree->setSortingEnabled(false);
    m_tree->clear();
    QTreeWidgetItem *selected = nullptr;
    m_listening = 0;
    m_established = 0;
    for (const ConnectionInfo &connection : m_snapshot.connections) {
        if (connection.state == QStringLiteral("LISTEN")) {
            ++m_listening;
        } else if (connection.state == QStringLiteral("ESTABLISHED")) {
            ++m_established;
        }
        auto *item = new QTreeWidgetItem();
        item->setText(0, connection.protocol);
        item->setText(1, endpointText(connection.localAddress, connection.localPort));
        item->setText(2,
                      connection.remoteAddress.isEmpty()
                          ? QStringLiteral("*")
                          : endpointText(connection.remoteAddress, connection.remotePort));
        item->setText(3, connection.state.isEmpty() ? QStringLiteral("—") : connection.state);
        if (connection.pid == 0) {
            item->setText(4, QStringLiteral("—"));
        } else if (processNames.contains(connection.pid)) {
            item->setText(4, processNames.value(connection.pid));
        } else {
            item->setText(4, QStringLiteral("PID %1").arg(connection.pid));
        }
        item->setData(0, Qt::UserRole, connectionKey(connection));
        m_tree->addTopLevelItem(item);
        if (connectionKey(connection) == m_selectedKey) {
            selected = item;
        }
    }
    m_tree->setSortingEnabled(true); m_tree->header()->setSortIndicatorShown(false);
    if (selected) {
        m_tree->setCurrentItem(selected);
    }
    applyFilter();
}

void ConnectionsPage::applyFilter()
{
    const QString needle = m_filter->text().trimmed();
    const int total = static_cast<int>(m_snapshot.connections.size());
    const QString summary = QStringLiteral("%1 connections · %2 listening · %3 established")
                                .arg(total)
                                .arg(m_listening)
                                .arg(m_established);
    if (needle.isEmpty()) {
        QTreeWidgetItemIterator it(m_tree);
        for (; *it; ++it) {
            (*it)->setHidden(false);
        }
        m_counts->setText(summary);
        return;
    }
    int visible = 0;
    QTreeWidgetItemIterator it(m_tree);
    for (; *it; ++it) {
        QTreeWidgetItem *item = *it;
        bool match = false;
        for (int column = 0; column < 5; ++column) {
            if (item->text(column).contains(needle, Qt::CaseInsensitive)) {
                match = true;
                break;
            }
        }
        item->setHidden(!match);
        if (match) {
            ++visible;
        }
    }
    m_counts->setText(QStringLiteral("%1 of %2").arg(visible).arg(total));
}

const ConnectionInfo *ConnectionsPage::selectedConnection() const
{
    if (!m_hasSnapshot || m_selectedKey.isEmpty()) {
        return nullptr;
    }
    for (const ConnectionInfo &connection : m_snapshot.connections) {
        if (connectionKey(connection) == m_selectedKey) {
            return &connection;
        }
    }
    return nullptr;
}

void ConnectionsPage::refreshDetail()
{
    const ConnectionInfo *found = selectedConnection();
    if (!found) {
        m_detail->setText(QStringLiteral("No connection selected"));
        return;
    }
    QString text = QStringLiteral("%1 %2 → %3")
                       .arg(found->protocol,
                            endpointText(found->localAddress, found->localPort),
                            found->remoteAddress.isEmpty()
                                ? QStringLiteral("*")
                                : endpointText(found->remoteAddress, found->remotePort));
    if (!found->state.isEmpty()) {
        text += QStringLiteral(" · %1").arg(found->state);
    }
    text += QStringLiteral(" · ");
    if (found->pid == 0) {
        text += QStringLiteral("owner unknown");
    } else {
        QString owner = QStringLiteral("PID %1").arg(found->pid);
        for (const ProcessInfo &process : m_snapshot.processes) {
            if (process.pid == found->pid) {
                owner = QStringLiteral("%1 (%2)").arg(process.name).arg(process.pid);
                break;
            }
        }
        text += owner;
    }
    m_detail->setText(text);
}

void ConnectionsPage::showContextMenu(const QPoint &position)
{
    QTreeWidgetItem *item = m_tree->itemAt(position);
    if (item) {
        m_tree->setCurrentItem(item);
    }
    QMenu menu(this);
    const bool hasSelection = selectedConnection() != nullptr;
    QAction *copyLocalAction = menu.addAction(QStringLiteral("Copy Local"));
    QAction *copyRemoteAction = menu.addAction(QStringLiteral("Copy Remote"));
    QAction *copyRowAction = menu.addAction(QStringLiteral("Copy Row"));
    for (QAction *action : {copyLocalAction, copyRemoteAction, copyRowAction}) {
        action->setEnabled(hasSelection);
    }
    connect(copyLocalAction, &QAction::triggered, this, [this]() {
        if (const ConnectionInfo *target = selectedConnection()) {
            QGuiApplication::clipboard()->setText(
                endpointText(target->localAddress, target->localPort));
        }
    });
    connect(copyRemoteAction, &QAction::triggered, this, [this]() {
        if (const ConnectionInfo *target = selectedConnection()) {
            QGuiApplication::clipboard()->setText(
                target->remoteAddress.isEmpty()
                    ? QStringLiteral("*")
                    : endpointText(target->remoteAddress, target->remotePort));
        }
    });
    connect(copyRowAction, &QAction::triggered, this, [this]() {
        if (const ConnectionInfo *target = selectedConnection()) {
            QGuiApplication::clipboard()->setText(
                QStringLiteral("%1\t%2\t%3\t%4")
                    .arg(target->protocol,
                         endpointText(target->localAddress, target->localPort),
                         target->remoteAddress.isEmpty()
                             ? QStringLiteral("*")
                             : endpointText(target->remoteAddress, target->remotePort),
                         target->state.isEmpty() ? QStringLiteral("—") : target->state));
        }
    });
    menu.exec(m_tree->viewport()->mapToGlobal(position));
}

} // namespace tmog::ui
