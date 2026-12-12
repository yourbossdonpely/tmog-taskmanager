#include "ui/services_page.h"

#include "core/audit.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QThread>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

namespace tmog::ui {

void ServiceWorker::run(int actionValue, const QString &name)
{
    const auto action = static_cast<ServiceAction>(actionValue);
    const ActionResult result = performServiceAction(name, action);
    emit finished(result.ok, result.message, actionValue, name);
}

ServiceWorker::ServiceWorker(QObject *parent)
    : QObject(parent)
{
}

namespace {

class ServicesRowItem : public QTreeWidgetItem
{
public:
    using QTreeWidgetItem::QTreeWidgetItem;

    bool operator<(const QTreeWidgetItem &other) const override
    {
        const int column = treeWidget() ? treeWidget()->sortColumn() : 0;
        return text(column).toLower() < other.text(column).toLower();
    }
};

QLabel *sectionLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("SignalLabel"));
    return label;
}

} // namespace

ServicesPage::ServicesPage(QWidget *parent)
    : QWidget(parent)
    , m_theme(themeById(QStringLiteral("dark")))
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(22, 0, 16, 18);
    outer->setSpacing(12);

    auto *toolbar = new QHBoxLayout();
    toolbar->setSpacing(12);
    m_filter = new QLineEdit(this);
    m_filter->setPlaceholderText(QStringLiteral("Filter services"));
    m_filter->setClearButtonEnabled(true);
    toolbar->addWidget(m_filter, 1);
    m_startButton = new QPushButton(QStringLiteral("Start"), this);
    m_startButton->setObjectName(QStringLiteral("GhostButton"));
    toolbar->addWidget(m_startButton);
    m_stopButton = new QPushButton(QStringLiteral("Stop"), this);
    m_stopButton->setObjectName(QStringLiteral("GhostButton"));
    toolbar->addWidget(m_stopButton);
    m_restartButton = new QPushButton(QStringLiteral("Restart"), this);
    m_restartButton->setObjectName(QStringLiteral("GhostButton"));
    toolbar->addWidget(m_restartButton);
    m_counts = new QLabel(QStringLiteral("—"), this);
    m_counts->setObjectName(QStringLiteral("MetricDetail"));
    toolbar->addWidget(m_counts);
    outer->addLayout(toolbar);

    m_tree = new QTreeWidget(this);
    m_tree->setObjectName(QStringLiteral("ProcessTree"));
    m_tree->setColumnCount(5);
    m_tree->setHeaderLabels({QStringLiteral("Name"),
                             QStringLiteral("Description"),
                             QStringLiteral("State"),
                             QStringLiteral("Startup"),
                             QStringLiteral("Detail")});
    m_tree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    for (int column = 2; column < 5; ++column) {
        m_tree->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    }
    m_tree->header()->setSortIndicatorShown(false);
    m_tree->setUniformRowHeights(true);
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
    detailLayout->addWidget(sectionLabel(QStringLiteral("Selected service"), detail));
    m_detail = new QLabel(QStringLiteral("No service selected"), detail);
    m_detail->setWordWrap(true);
    m_detail->setTextInteractionFlags(Qt::TextSelectableByMouse);
    detailLayout->addWidget(m_detail);
    detailLayout->addWidget(sectionLabel(QStringLiteral("Recent actions"), detail));
    m_audit = new QLabel(QStringLiteral("No actions yet this session"), detail);
    m_audit->setWordWrap(true);
    m_audit->setTextInteractionFlags(Qt::TextSelectableByMouse);
    detailLayout->addWidget(m_audit);
    outer->addWidget(detail);

    connect(m_filter, &QLineEdit::textChanged, this, [this]() { applyFilter(); });
    connect(m_tree, &QTreeWidget::itemSelectionChanged, this, [this]() {
        const QTreeWidgetItem *current = m_tree->currentItem();
        m_selectedName =
            current ? current->data(0, Qt::UserRole).toString() : QString();
        if (!m_selectedName.isEmpty()) {
            m_access = queryServiceAccess(m_selectedName);
        }
        updateButtons();
        refreshDetail();
    });
    connect(m_tree, &QWidget::customContextMenuRequested, this,
            &ServicesPage::showContextMenu);
    connect(m_startButton, &QPushButton::clicked, this, [this]() {
        requestAction(static_cast<int>(ServiceAction::Start));
    });
    connect(m_stopButton, &QPushButton::clicked, this, [this]() {
        requestAction(static_cast<int>(ServiceAction::Stop));
    });
    connect(m_restartButton, &QPushButton::clicked, this, [this]() {
        requestAction(static_cast<int>(ServiceAction::Restart));
    });
    updateButtons();
}

// The action thread only exists once an action has been requested: a page that
// is open but idle owns no thread, so shutdown has nothing to race with.
void ServicesPage::ensureWorker()
{
    if (m_thread) {
        return;
    }
    m_thread = new QThread(this);
    m_worker = new ServiceWorker();
    m_worker->moveToThread(m_thread);
    connect(this, &ServicesPage::runRequested, m_worker, &ServiceWorker::run);
    connect(m_worker, &ServiceWorker::finished, this, &ServicesPage::onWorkerFinished);
    m_thread->start();
}

ServicesPage::~ServicesPage()
{
    if (m_thread) {
        m_thread->quit();
        if (!m_thread->wait(35000)) {
            m_thread->terminate();
            m_thread->wait();
        }
    }
    delete m_worker;
}

void ServicesPage::apply(const MetricsSnapshot &snapshot)
{
    m_snapshot = snapshot;
    m_hasSnapshot = true;
    rebuildTable();
    refreshDetail();
    refreshAudit();
}

void ServicesPage::setTheme(const ThemeTokens &theme)
{
    m_theme = theme;
}

void ServicesPage::requestAction(int actionValue)
{
    const ServiceInfo *target = selectedService();
    if (!target || m_working) {
        return;
    }
    const auto action = static_cast<ServiceAction>(actionValue);
    QString title;
    QString text;
    switch (action) {
    case ServiceAction::Start:
        title = QStringLiteral("Start service?");
        text = QStringLiteral("Start '%1'?").arg(target->displayName);
        break;
    case ServiceAction::Stop:
        title = QStringLiteral("Stop service?");
        text = QStringLiteral("Stop '%1'? Stopping system services can destabilize "
                              "the machine.")
                   .arg(target->displayName);
        break;
    case ServiceAction::Restart:
        title = QStringLiteral("Restart service?");
        text = QStringLiteral("Restart '%1'?").arg(target->displayName);
        break;
    }
    if (QMessageBox::question(this, title, text) != QMessageBox::Yes) {
        return;
    }
    ensureWorker();
    m_working = true;
    updateButtons();
    m_counts->setText(QStringLiteral("%1 '%2'…")
                          .arg(serviceActionName(action), target->displayName));
    emit runRequested(actionValue, target->name);
}

void ServicesPage::onWorkerFinished(bool ok,
                                    const QString &message,
                                    int actionValue,
                                    const QString &name)
{
    m_working = false;
    refreshAudit();
    if (!ok) {
        QMessageBox::warning(this,
                             QStringLiteral("Action failed"),
                             QStringLiteral("%1 '%2': %3")
                                 .arg(serviceActionName(static_cast<ServiceAction>(actionValue)),
                                      name,
                                      message));
    }
    updateButtons();
    emit servicesChanged();
}

void ServicesPage::rebuildTable()
{
    m_tree->setSortingEnabled(false);
    m_tree->clear();
    QTreeWidgetItem *selected = nullptr;
    for (const ServiceInfo &service : m_snapshot.services) {
        auto *item = new ServicesRowItem();
        item->setText(0, service.name);
        item->setText(1,
                      service.displayName.isEmpty() ? QStringLiteral("—")
                                                  : service.displayName);
        item->setText(2, service.state);
        item->setText(3, service.startup);
        item->setText(4, service.detail.isEmpty() ? QStringLiteral("—") : service.detail);
        item->setData(0, Qt::UserRole, service.name);
        m_tree->addTopLevelItem(item);
        if (service.name == m_selectedName) {
            selected = item;
        }
    }
    m_tree->setSortingEnabled(true); m_tree->header()->setSortIndicatorShown(false);
    if (selected) {
        m_tree->setCurrentItem(selected);
    }
    applyFilter();
}

void ServicesPage::applyFilter()
{
    const QString needle = m_filter->text().trimmed();
    QTreeWidgetItemIterator it(m_tree);
    for (; *it; ++it) {
        QTreeWidgetItem *item = *it;
        if (needle.isEmpty()) {
            item->setHidden(false);
            continue;
        }
        bool match = false;
        for (int column = 0; column < 5; ++column) {
            if (item->text(column).contains(needle, Qt::CaseInsensitive)) {
                match = true;
                break;
            }
        }
        item->setHidden(!match);
    }
    updateCounts();
}

void ServicesPage::updateCounts()
{
    if (m_working) {
        return;
    }
    const int total = static_cast<int>(m_snapshot.services.size());
    if (!m_snapshot.servicesError.isEmpty()) {
        m_counts->setText(
            QStringLiteral("services unavailable: %1").arg(m_snapshot.servicesError));
        return;
    }
    QString base;
    if (total == 0) {
        base = QStringLiteral("No services");
    } else {
        base = QStringLiteral("%1 services").arg(total);
    }
    if (!m_snapshot.servicesScope.isEmpty()) {
        base += QStringLiteral(" · %1").arg(m_snapshot.servicesScope);
    }
    if (m_filter->text().trimmed().isEmpty()) {
        m_counts->setText(base);
        return;
    }
    int visible = 0;
    QTreeWidgetItemIterator it(m_tree);
    for (; *it; ++it) {
        if (!(*it)->isHidden()) {
            ++visible;
        }
    }
    m_counts->setText(QStringLiteral("%1 of %2").arg(visible).arg(total));
}

const ServiceInfo *ServicesPage::selectedService() const
{
    if (!m_hasSnapshot || m_selectedName.isEmpty()) {
        return nullptr;
    }
    for (const ServiceInfo &service : m_snapshot.services) {
        if (service.name == m_selectedName) {
            return &service;
        }
    }
    return nullptr;
}

void ServicesPage::refreshDetail()
{
    const ServiceInfo *found = selectedService();
    if (!found) {
        m_detail->setText(QStringLiteral("No service selected"));
        return;
    }
    m_detail->setText(
        QStringLiteral("%1 — %2 · %3%4")
            .arg(found->displayName.isEmpty() ? found->name : found->displayName,
                 found->state.toLower(),
                 found->startup.toLower(),
                 found->detail.isEmpty()
                     ? QString()
                     : QStringLiteral(" · %1").arg(found->detail)));
}

void ServicesPage::refreshAudit()
{
    m_audit->setText(auditSummary(4));
}

void ServicesPage::updateButtons()
{
    const ServiceInfo *target = selectedService();
    const bool hasSelection = target != nullptr;
    const bool canStart = hasSelection && !m_working && !target->running
        && !target->transitional && m_access.canStart;
    const bool canStop = hasSelection && !m_working && target->running
        && !target->transitional && m_access.canStop;
    const bool canRestart = hasSelection && !m_working && target->running
        && !target->transitional && m_access.canStart && m_access.canStop;
    m_startButton->setEnabled(canStart);
    m_stopButton->setEnabled(canStop);
    m_restartButton->setEnabled(canRestart);
    QString startTip;
    QString stopTip;
    QString restartTip;
    if (!hasSelection) {
        startTip = stopTip = restartTip = QStringLiteral("Select a service.");
    } else if (m_working) {
        startTip = stopTip = restartTip = QStringLiteral("An action is already running.");
    } else if (target->transitional) {
        startTip = stopTip = restartTip =
            QStringLiteral("The service is changing state; wait for it to settle.");
    } else if (!m_access.reason.isEmpty()
               && !(m_access.canStart || m_access.canStop)) {
        startTip = stopTip = restartTip = m_access.reason;
    } else {
        startTip = target->running
            ? QStringLiteral("Already running.")
            : (m_access.canStart ? QString()
                                 : m_access.reason);
        stopTip = !target->running
            ? QStringLiteral("Already stopped.")
            : (m_access.canStop ? QString() : m_access.reason);
        restartTip = !target->running
            ? QStringLiteral("Start the service instead; there is nothing to restart.")
            : ((m_access.canStart && m_access.canStop) ? QString() : m_access.reason);
    }
    m_startButton->setToolTip(startTip);
    m_stopButton->setToolTip(stopTip);
    m_restartButton->setToolTip(restartTip);
}

void ServicesPage::showContextMenu(const QPoint &position)
{
    QTreeWidgetItem *item = m_tree->itemAt(position);
    if (item) {
        m_tree->setCurrentItem(item);
    }
    QMenu menu(this);
    QAction *startAction = menu.addAction(QStringLiteral("Start"));
    QAction *stopAction = menu.addAction(QStringLiteral("Stop"));
    QAction *restartAction = menu.addAction(QStringLiteral("Restart"));
    startAction->setEnabled(m_startButton->isEnabled());
    stopAction->setEnabled(m_stopButton->isEnabled());
    restartAction->setEnabled(m_restartButton->isEnabled());
    menu.addSeparator();
    QAction *copyRowAction = menu.addAction(QStringLiteral("Copy Row"));
    copyRowAction->setEnabled(selectedService() != nullptr);
    connect(startAction, &QAction::triggered, this, [this]() {
        requestAction(static_cast<int>(ServiceAction::Start));
    });
    connect(stopAction, &QAction::triggered, this, [this]() {
        requestAction(static_cast<int>(ServiceAction::Stop));
    });
    connect(restartAction, &QAction::triggered, this, [this]() {
        requestAction(static_cast<int>(ServiceAction::Restart));
    });
    connect(copyRowAction, &QAction::triggered, this, [this]() {
        if (const ServiceInfo *service = selectedService()) {
            QGuiApplication::clipboard()->setText(
                QStringLiteral("%1\t%2\t%3\t%4\t%5")
                    .arg(service->name,
                         service->displayName,
                         service->state,
                         service->startup,
                         service->detail));
        }
    });
    menu.exec(m_tree->viewport()->mapToGlobal(position));
}

} // namespace tmog::ui
