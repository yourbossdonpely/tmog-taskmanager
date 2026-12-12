#include "ui/app_history_page.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

namespace tmog::ui {

namespace {

class AppHistoryRowItem : public QTreeWidgetItem
{
public:
    using QTreeWidgetItem::QTreeWidgetItem;

    bool operator<(const QTreeWidgetItem &other) const override
    {
        const int column = treeWidget() ? treeWidget()->sortColumn() : 0;
        if (column == 0) {
            return text(0).toLower() < other.text(0).toLower();
        }
        return data(column, Qt::UserRole).toDouble()
            < other.data(column, Qt::UserRole).toDouble();
    }
};

} // namespace

AppHistoryPage::AppHistoryPage(QWidget *parent)
    : QWidget(parent)
    , m_theme(themeById(QStringLiteral("dark")))
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(22, 0, 16, 18);
    outer->setSpacing(12);

    auto *toolbar = new QHBoxLayout();
    toolbar->setSpacing(12);
    m_filter = new QLineEdit(this);
    m_filter->setPlaceholderText(QStringLiteral("Filter applications"));
    m_filter->setClearButtonEnabled(true);
    toolbar->addWidget(m_filter, 1);
    m_resetButton = new QPushButton(QStringLiteral("Reset"), this);
    m_resetButton->setObjectName(QStringLiteral("GhostButton"));
    toolbar->addWidget(m_resetButton);
    m_counts = new QLabel(QStringLiteral("—"), this);
    m_counts->setObjectName(QStringLiteral("MetricDetail"));
    toolbar->addWidget(m_counts);
    outer->addLayout(toolbar);

    m_tree = new QTreeWidget(this);
    m_tree->setObjectName(QStringLiteral("ProcessTree"));
    m_tree->setColumnCount(6);
    m_tree->setHeaderLabels({QStringLiteral("Application"),
                             QStringLiteral("CPU time"),
                             QStringLiteral("Avg CPU"),
                             QStringLiteral("Peak memory"),
                             QStringLiteral("Run time"),
                             QStringLiteral("Last seen")});
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int column = 1; column < 6; ++column) {
        m_tree->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    }
    m_tree->header()->setSortIndicatorShown(false);
    m_tree->setUniformRowHeights(true);
    m_tree->setSortingEnabled(true); m_tree->header()->setSortIndicatorShown(false);
    m_tree->sortByColumn(1, Qt::DescendingOrder);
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
    auto *detailTitle = new QLabel(QStringLiteral("Selected application"), detail);
    detailTitle->setObjectName(QStringLiteral("SignalLabel"));
    detailLayout->addWidget(detailTitle);
    m_detail = new QLabel(QStringLiteral("No application selected"), detail);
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
    connect(m_tree, &QWidget::customContextMenuRequested, this,
            &AppHistoryPage::showContextMenu);
    connect(m_resetButton, &QPushButton::clicked, this, &AppHistoryPage::confirmReset);
}

void AppHistoryPage::apply(const MetricsSnapshot &snapshot)
{
    m_snapshot = snapshot;
    m_hasSnapshot = true;
    rebuildTable();
    refreshDetail();
}

void AppHistoryPage::setTheme(const ThemeTokens &theme)
{
    m_theme = theme;
}

void AppHistoryPage::confirmReset()
{
    const auto answer = QMessageBox::question(
        this,
        QStringLiteral("Reset history?"),
        QStringLiteral("Clear all accumulated per-application history? "
                       "This cannot be undone."));
    if (answer == QMessageBox::Yes) {
        emit resetRequested();
    }
}

void AppHistoryPage::rebuildTable()
{
    m_tree->setSortingEnabled(false);
    m_tree->clear();
    QTreeWidgetItem *selected = nullptr;
    m_totalCpuSeconds = 0.0;
    for (const AppHistoryEntry &entry : m_snapshot.appHistory) {
        m_totalCpuSeconds += entry.cpuSeconds;
        auto *item = new AppHistoryRowItem();
        item->setText(0, entry.displayName);
        item->setText(1, formatCpuTime(static_cast<quint64>(entry.cpuSeconds * 1000.0)));
        item->setText(2, formatPercent(appHistoryAvgCpu(entry)));
        item->setText(3, formatBytes(entry.peakRssBytes));
        item->setText(4, formatDuration(static_cast<qint64>(entry.runSeconds * 1000.0)));
        item->setText(5, formatStartTime(entry.lastSeenMs));
        item->setData(0, Qt::UserRole, entry.key);
        item->setData(1, Qt::UserRole, entry.cpuSeconds);
        item->setData(2, Qt::UserRole, appHistoryAvgCpu(entry));
        item->setData(3, Qt::UserRole, static_cast<qulonglong>(entry.peakRssBytes));
        item->setData(4, Qt::UserRole, entry.runSeconds);
        item->setData(5, Qt::UserRole, static_cast<qulonglong>(entry.lastSeenMs));
        for (int column = 1; column < 6; ++column) {
            item->setTextAlignment(column, Qt::AlignRight | Qt::AlignVCenter);
        }
        m_tree->addTopLevelItem(item);
        if (entry.key == m_selectedKey) {
            selected = item;
        }
    }
    m_tree->setSortingEnabled(true); m_tree->header()->setSortIndicatorShown(false);
    if (selected) {
        m_tree->setCurrentItem(selected);
    }
    applyFilter();
}

void AppHistoryPage::applyFilter()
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
        for (int column = 0; column < 6; ++column) {
            if (item->text(column).contains(needle, Qt::CaseInsensitive)) {
                match = true;
                break;
            }
        }
        item->setHidden(!match);
    }
    updateCounts();
}

void AppHistoryPage::updateCounts()
{
    const int total = static_cast<int>(m_snapshot.appHistory.size());
    if (total == 0) {
        m_counts->setText(QStringLiteral("No history yet"));
        return;
    }
    if (m_filter->text().trimmed().isEmpty()) {
        m_counts->setText(QStringLiteral("%1 apps · %2 CPU time")
                              .arg(total)
                              .arg(formatCpuTime(
                                  static_cast<quint64>(m_totalCpuSeconds * 1000.0))));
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

const AppHistoryEntry *AppHistoryPage::selectedEntry() const
{
    if (!m_hasSnapshot || m_selectedKey.isEmpty()) {
        return nullptr;
    }
    for (const AppHistoryEntry &entry : m_snapshot.appHistory) {
        if (entry.key == m_selectedKey) {
            return &entry;
        }
    }
    return nullptr;
}

void AppHistoryPage::refreshDetail()
{
    const AppHistoryEntry *found = selectedEntry();
    if (!found) {
        m_detail->setText(QStringLiteral(
            "No application selected. History accumulates while TaskManagerOG "
            "runs and persists across sessions; per-application network and "
            "energy are not measured yet."));
        return;
    }
    m_detail->setText(
        QStringLiteral("%1 · %2 samples · %3 CPU time · %4 average · peak %5 · last seen %6")
            .arg(found->displayName)
            .arg(found->samples)
            .arg(formatCpuTime(static_cast<quint64>(found->cpuSeconds * 1000.0)))
            .arg(formatPercent(appHistoryAvgCpu(*found)))
            .arg(formatBytes(found->peakRssBytes))
            .arg(formatStartTime(found->lastSeenMs)));
}

void AppHistoryPage::showContextMenu(const QPoint &position)
{
    QTreeWidgetItem *item = m_tree->itemAt(position);
    if (item) {
        m_tree->setCurrentItem(item);
    }
    QMenu menu(this);
    const AppHistoryEntry *target = selectedEntry();
    QAction *copyRowAction = menu.addAction(QStringLiteral("Copy Row"));
    copyRowAction->setEnabled(target != nullptr);
    connect(copyRowAction, &QAction::triggered, this, [this]() {
        if (const AppHistoryEntry *entry = selectedEntry()) {
            QGuiApplication::clipboard()->setText(
                QStringLiteral("%1\t%2\t%3\t%4\t%5\t%6")
                    .arg(entry->displayName,
                         formatCpuTime(static_cast<quint64>(entry->cpuSeconds * 1000.0)),
                         formatPercent(appHistoryAvgCpu(*entry)),
                         formatBytes(entry->peakRssBytes),
                         formatDuration(static_cast<qint64>(entry->runSeconds * 1000.0)),
                         formatStartTime(entry->lastSeenMs)));
        }
    });
    menu.exec(m_tree->viewport()->mapToGlobal(position));
}

} // namespace tmog::ui
