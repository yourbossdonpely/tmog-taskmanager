#include "ui/processes_page.h"

#include "core/process_actions.h"
#include "ui/percent_bar.h"

#include <QComboBox>
#include <QDateTime>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QClipboard>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

#include <algorithm>

namespace tmog::ui {

namespace {

class ProcessRowItem : public QTreeWidgetItem
{
public:
    using QTreeWidgetItem::QTreeWidgetItem;

    bool operator<(const QTreeWidgetItem &other) const override
    {
        const int column = treeWidget() ? treeWidget()->sortColumn() : 0;
        if (column == 0) {
            return text(0).toLower() < other.text(0).toLower();
        }
        return data(column, Qt::UserRole).toDouble() < other.data(column, Qt::UserRole).toDouble();
    }
};

} // namespace

ProcessesPage::ProcessesPage(QWidget *parent)
    : QWidget(parent)
    , m_theme(themeById(QStringLiteral("dark")))
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(22, 0, 16, 18);
    outer->setSpacing(12);

    auto *toolbar = new QHBoxLayout();
    toolbar->setSpacing(12);
    m_view = new QComboBox(this);
    m_view->addItems({QStringLiteral("Tree"), QStringLiteral("Flat list")});
    m_view->setFixedWidth(160);
    toolbar->addWidget(m_view);
    m_filter = new QLineEdit(this);
    m_filter->setPlaceholderText(QStringLiteral("Filter by name or PID"));
    m_filter->setClearButtonEnabled(true);
    toolbar->addWidget(m_filter, 1);
    m_counts = new QLabel(QStringLiteral("—"), this);
    m_counts->setObjectName(QStringLiteral("MetricDetail"));
    toolbar->addWidget(m_counts);
    outer->addLayout(toolbar);

    m_tree = new QTreeWidget(this);
    m_tree->setObjectName(QStringLiteral("ProcessTree"));
    m_tree->setColumnCount(5);
    m_tree->setHeaderLabels({QStringLiteral("Name"),
                             QStringLiteral("PID"),
                             QStringLiteral("Threads"),
                             QStringLiteral("CPU"),
                             QStringLiteral("Memory")});
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int column = 1; column < 5; ++column) {
        m_tree->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    }
    for (int column = 1; column < 5; ++column) {
        m_tree->headerItem()->setTextAlignment(column, Qt::AlignRight | Qt::AlignVCenter);
    }
    m_tree->header()->setSortIndicatorShown(false);
    m_tree->header()->setSectionsClickable(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setSortingEnabled(true); m_tree->header()->setSortIndicatorShown(false);
    m_tree->sortByColumn(3, Qt::DescendingOrder);
    m_tree->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_cpuDelegate = new PercentBarDelegate(m_tree);
    m_cpuDelegate->setAccent(m_theme.cpu);
    m_tree->setItemDelegateForColumn(3, m_cpuDelegate);
    outer->addWidget(m_tree, 1);

    auto *detail = new QFrame(this);
    detail->setObjectName(QStringLiteral("Card"));
    detail->setMinimumHeight(0);
    detail->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    auto *detailOuter = new QVBoxLayout(detail);
    detailOuter->setContentsMargins(18, 12, 18, 12);
    detailOuter->setSpacing(8);
    m_detailTitle = new QLabel(QStringLiteral("No process selected"), detail);
    m_detailTitle->setObjectName(QStringLiteral("CardTitle"));
    detailOuter->addWidget(m_detailTitle);
    // The detail body collapses when nothing is selected so the table keeps
    // the space; it expands to fit its content on selection.
    auto *body = new QWidget(detail);
    auto *columns = new QHBoxLayout(body);
    columns->setContentsMargins(0, 0, 0, 0);
    columns->setSpacing(24);
    m_detailBody = body;
    const auto group = [&](const QString &title) {
        auto *box = new QVBoxLayout();
        box->setSpacing(4);
        auto *header = new QLabel(title, detail);
        header->setObjectName(QStringLiteral("SignalLabel"));
        box->addWidget(header);
        auto *form = new QFormLayout();
        form->setHorizontalSpacing(10);
        form->setVerticalSpacing(3);
        box->addLayout(form);
        columns->addLayout(box, 1);
        return form;
    };
    QFormLayout *identity = group(QStringLiteral("IDENTITY"));
    m_detailPid = new QLabel(detail);
    identity->addRow(QStringLiteral("PID"), m_detailPid);
    m_detailParent = new QLabel(detail);
    identity->addRow(QStringLiteral("Parent"), m_detailParent);
    m_detailThreads = new QLabel(detail);
    identity->addRow(QStringLiteral("Threads"), m_detailThreads);
    QFormLayout *lifetime = group(QStringLiteral("LIFETIME"));
    m_detailStarted = new QLabel(detail);
    lifetime->addRow(QStringLiteral("Started"), m_detailStarted);
    m_detailUptime = new QLabel(detail);
    lifetime->addRow(QStringLiteral("Uptime"), m_detailUptime);
    QFormLayout *processor = group(QStringLiteral("PROCESSOR"));
    m_detailCpu = new QLabel(detail);
    processor->addRow(QStringLiteral("CPU"), m_detailCpu);
    m_detailCpuTime = new QLabel(detail);
    processor->addRow(QStringLiteral("CPU time"), m_detailCpuTime);
    QFormLayout *memory = group(QStringLiteral("MEMORY"));
    m_detailMemory = new QLabel(detail);
    memory->addRow(QStringLiteral("Working set"), m_detailMemory);
    detailOuter->addWidget(body);
    body->setVisible(false);
    outer->addWidget(detail);

    connect(m_view,
            qOverload<int>(&QComboBox::currentIndexChanged),
            this,
            [this]() { rebuildTree(); });
    connect(m_filter, &QLineEdit::textChanged, this, [this]() { applyFilter(); });
    connect(m_tree, &QTreeWidget::itemSelectionChanged, this, [this]() {
        const QTreeWidgetItem *current = m_tree->currentItem();
        m_selectedPid =
            current ? static_cast<qint64>(current->data(0, Qt::UserRole).toUInt()) : -1;
        refreshDetail();
    });
    connect(m_tree, &QWidget::customContextMenuRequested, this, &ProcessesPage::showContextMenu);
}

void ProcessesPage::apply(const MetricsSnapshot &snapshot)
{
    m_snapshot = snapshot;
    m_hasSnapshot = true;
    rebuildTree();
    refreshDetail();
}

void ProcessesPage::setTheme(const ThemeTokens &theme)
{
    m_theme = theme;
    if (m_cpuDelegate) {
        m_cpuDelegate->setAccent(theme.cpu);
    }
}

void ProcessesPage::rebuildTree()
{
    m_expanded.clear();
    QTreeWidgetItemIterator it(m_tree);
    for (; *it; ++it) {
        if ((*it)->isExpanded()) {
            m_expanded.insert((*it)->data(0, Qt::UserRole).toUInt());
        }
    }
    const bool treeMode = m_view->currentIndex() == 0;
    double maxCpu = 0.0;
    for (const ProcessInfo &process : m_snapshot.processes) {
        if (process.cpuPercent.has_value()) {
            maxCpu = std::max(maxCpu, *process.cpuPercent);
        }
    }
    m_tree->setSortingEnabled(false);
    m_tree->clear();
    QHash<quint32, QTreeWidgetItem *> byPid;
    QHash<quint32, quint32> parentOf;
    const int rowHeight = m_tree->fontMetrics().height() + 10;
    for (const ProcessInfo &process : m_snapshot.processes) {
        auto *item = new ProcessRowItem();
        item->setSizeHint(0, QSize(0, rowHeight));
        item->setText(0, process.name);
        item->setData(0, Qt::UserRole, process.pid);
        item->setText(1, QString::number(process.pid));
        item->setData(1, Qt::UserRole, process.pid);
        item->setText(2, process.threads > 0 ? QString::number(process.threads) : QStringLiteral("—"));
        item->setData(2, Qt::UserRole, process.threads);
        item->setText(
            3, process.cpuPercent.has_value() ? formatPercent(*process.cpuPercent) : QStringLiteral("—"));
        item->setData(3, Qt::UserRole, process.cpuPercent.value_or(-1.0));
        item->setData(3,
                      Qt::UserRole + 1,
                      process.cpuPercent.has_value() && maxCpu > 0.0 ? *process.cpuPercent / maxCpu
                                                                    : 0.0);
        item->setText(4, process.rssBytes > 0 ? formatBytes(process.rssBytes) : QStringLiteral("—"));
        item->setData(4, Qt::UserRole, static_cast<qulonglong>(process.rssBytes));
        item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(4, Qt::AlignRight | Qt::AlignVCenter);
        byPid.insert(process.pid, item);
        parentOf.insert(process.pid, process.ppid);
    }
    QTreeWidgetItem *selected = nullptr;
    for (auto it2 = byPid.begin(); it2 != byPid.end(); ++it2) {
        QTreeWidgetItem *item = it2.value();
        const quint32 ppid = parentOf.value(it2.key(), 0);
        QTreeWidgetItem *parent =
            (treeMode && ppid != 0 && ppid != it2.key()) ? byPid.value(ppid, nullptr) : nullptr;
        if (parent) {
            parent->addChild(item);
        } else {
            m_tree->addTopLevelItem(item);
        }
        if (m_expanded.contains(it2.key())) {
            item->setExpanded(true);
        }
        if (static_cast<qint64>(it2.key()) == m_selectedPid) {
            selected = item;
        }
    }
    m_tree->setSortingEnabled(true); m_tree->header()->setSortIndicatorShown(false);
    if (selected) {
        m_tree->setCurrentItem(selected);
    }
    applyFilter();
}

void ProcessesPage::applyFilter()
{
    const QString needle = m_filter->text().trimmed();
    const int total = static_cast<int>(m_snapshot.processes.size());
    if (needle.isEmpty()) {
        QTreeWidgetItemIterator it(m_tree);
        for (; *it; ++it) {
            (*it)->setHidden(false);
        }
        m_counts->setText(QStringLiteral("%1 processes").arg(total));
        return;
    }
    QVector<QTreeWidgetItem *> matched;
    QTreeWidgetItemIterator it(m_tree);
    for (; *it; ++it) {
        QTreeWidgetItem *item = *it;
        const bool match = item->text(0).contains(needle, Qt::CaseInsensitive)
            || QString::number(item->data(0, Qt::UserRole).toUInt()).contains(needle);
        item->setHidden(!match);
        if (match) {
            matched.append(item);
        }
    }
    for (QTreeWidgetItem *item : matched) {
        for (QTreeWidgetItem *parent = item->parent(); parent; parent = parent->parent()) {
            parent->setHidden(false);
        }
    }
    int visible = 0;
    QTreeWidgetItemIterator count(m_tree);
    for (; *count; ++count) {
        if (!(*count)->isHidden()) {
            ++visible;
        }
    }
    m_counts->setText(QStringLiteral("%1 of %2").arg(visible).arg(total));
}

const ProcessInfo *ProcessesPage::selectedProcess() const
{
    if (!m_hasSnapshot || m_selectedPid < 0) {
        return nullptr;
    }
    for (const ProcessInfo &process : m_snapshot.processes) {
        if (static_cast<qint64>(process.pid) == m_selectedPid) {
            return &process;
        }
    }
    return nullptr;
}

void ProcessesPage::refreshDetail()
{
    const ProcessInfo *found = selectedProcess();
    if (!found) {
        if (m_detailBody) {
            m_detailBody->setVisible(false);
        }
        m_detailTitle->setText(QStringLiteral("No process selected"));
        m_detailPid->setText(QStringLiteral("—"));
        m_detailParent->setText(QStringLiteral("—"));
        m_detailThreads->setText(QStringLiteral("—"));
        m_detailStarted->setText(QStringLiteral("—"));
        m_detailUptime->setText(QStringLiteral("—"));
        m_detailCpu->setText(QStringLiteral("—"));
        m_detailCpuTime->setText(QStringLiteral("—"));
        m_detailMemory->setText(QStringLiteral("—"));
        return;
    }
    if (m_detailBody) {
        m_detailBody->setVisible(true);
    }
    m_detailTitle->setText(QStringLiteral("%1 (%2)").arg(found->name).arg(found->pid));
    m_detailPid->setText(QString::number(found->pid));
    QString parent = QString::number(found->ppid);
    for (const ProcessInfo &process : m_snapshot.processes) {
        if (process.pid == found->ppid) {
            parent += QStringLiteral(" (%1)").arg(process.name);
            break;
        }
    }
    m_detailParent->setText(found->ppid == 0 ? QStringLiteral("—") : parent);
    m_detailThreads->setText(found->threads > 0 ? QString::number(found->threads) : QStringLiteral("—"));
    m_detailStarted->setText(formatStartTime(found->startWallMs));
    m_detailUptime->setText(found->startWallMs > 0
                                ? formatDuration(QDateTime::currentMSecsSinceEpoch() - found->startWallMs)
                                : QStringLiteral("—"));
    m_detailCpu->setText(
        found->cpuPercent.has_value() ? formatPercent(*found->cpuPercent) : QStringLiteral("—"));
    m_detailCpuTime->setText(formatCpuTime(found->cpuTimeMs));
    m_detailMemory->setText(found->rssBytes > 0 ? formatBytes(found->rssBytes) : QStringLiteral("—"));
}

void ProcessesPage::runAction(ProcessAction action, bool confirm)
{
    const ProcessInfo *target = selectedProcess();
    if (!target) {
        return;
    }
    if (confirm) {
        const bool force = action == ProcessAction::ForceKill;
        const auto answer = QMessageBox::question(
            this,
            force ? QStringLiteral("Force quit process?") : QStringLiteral("End task?"),
            force ? QStringLiteral("Force quit \"%1\" (PID %2)? Unsaved work will be lost.")
                        .arg(target->name)
                        .arg(target->pid)
                    : QStringLiteral("End \"%1\" (PID %2)?").arg(target->name).arg(target->pid),
            QMessageBox::Yes | QMessageBox::No);
        if (answer != QMessageBox::Yes) {
            return;
        }
    }
    const ActionResult result = performProcessAction(target->pid, target->startToken, action);
    if (!result.ok) {
        QMessageBox::warning(this, QStringLiteral("Action failed"), result.message);
    }
}

void ProcessesPage::runPriority(ProcessPriority priority)
{
    const ProcessInfo *target = selectedProcess();
    if (!target) {
        return;
    }
    const ActionResult result = setProcessPriority(target->pid, target->startToken, priority);
    if (!result.ok) {
        QMessageBox::warning(this, QStringLiteral("Action failed"), result.message);
    }
}

void ProcessesPage::showContextMenu(const QPoint &position)
{
    QTreeWidgetItem *item = m_tree->itemAt(position);
    if (item) {
        m_tree->setCurrentItem(item);
    }
    QMenu menu(this);
    const bool hasSelection = selectedProcess() != nullptr;
    QAction *endAction = menu.addAction(QStringLiteral("End Task"));
    QAction *forceAction = menu.addAction(QStringLiteral("Force Quit"));
    menu.addSeparator();
    QAction *suspendAction = menu.addAction(QStringLiteral("Suspend"));
    QAction *resumeAction = menu.addAction(QStringLiteral("Resume"));
    QMenu *priorityMenu = menu.addMenu(QStringLiteral("Priority"));
    QAction *lowAction = priorityMenu->addAction(QStringLiteral("Low"));
    QAction *normalAction = priorityMenu->addAction(QStringLiteral("Normal"));
    QAction *highAction = priorityMenu->addAction(QStringLiteral("High"));
    menu.addSeparator();
    QAction *copyNameAction = menu.addAction(QStringLiteral("Copy Name"));
    QAction *copyPidAction = menu.addAction(QStringLiteral("Copy PID"));
    for (QAction *action : {endAction,
                            forceAction,
                            suspendAction,
                            resumeAction,
                            lowAction,
                            normalAction,
                            highAction,
                            copyNameAction,
                            copyPidAction}) {
        action->setEnabled(hasSelection);
    }
    connect(endAction, &QAction::triggered, this, [this]() { runAction(ProcessAction::End, true); });
    connect(forceAction, &QAction::triggered, this, [this]() {
        runAction(ProcessAction::ForceKill, true);
    });
    connect(suspendAction, &QAction::triggered, this, [this]() {
        runAction(ProcessAction::Suspend, false);
    });
    connect(resumeAction, &QAction::triggered, this, [this]() {
        runAction(ProcessAction::Resume, false);
    });
    connect(lowAction, &QAction::triggered, this, [this]() { runPriority(ProcessPriority::Low); });
    connect(normalAction, &QAction::triggered, this, [this]() {
        runPriority(ProcessPriority::Normal);
    });
    connect(highAction, &QAction::triggered, this, [this]() { runPriority(ProcessPriority::High); });
    connect(copyNameAction, &QAction::triggered, this, [this]() {
        if (const ProcessInfo *target = selectedProcess()) {
            QGuiApplication::clipboard()->setText(target->name);
        }
    });
    connect(copyPidAction, &QAction::triggered, this, [this]() {
        if (const ProcessInfo *target = selectedProcess()) {
            QGuiApplication::clipboard()->setText(QString::number(target->pid));
        }
    });
    menu.exec(m_tree->viewport()->mapToGlobal(position));
}

} // namespace tmog::ui
