#include "ui/startup_page.h"

#include "core/startup_actions.h"

#include <QDateTime>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QClipboard>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QStringList>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

namespace tmog::ui {

StartupPage::StartupPage(QWidget *parent)
    : QWidget(parent)
    , m_theme(themeById(QStringLiteral("dark")))
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(22, 0, 16, 18);
    outer->setSpacing(12);

    auto *toolbar = new QHBoxLayout();
    toolbar->setSpacing(12);
    m_filter = new QLineEdit(this);
    m_filter->setPlaceholderText(QStringLiteral("Filter by name, command, or location"));
    m_filter->setClearButtonEnabled(true);
    toolbar->addWidget(m_filter, 1);
    m_counts = new QLabel(QStringLiteral("—"), this);
    m_counts->setObjectName(QStringLiteral("MetricDetail"));
    toolbar->addWidget(m_counts);
    outer->addLayout(toolbar);

    m_tree = new QTreeWidget(this);
    m_tree->setObjectName(QStringLiteral("ProcessTree"));
    m_tree->setColumnCount(4);
    m_tree->setHeaderLabels(
        {QStringLiteral("Name"), QStringLiteral("State"), QStringLiteral("Scope"), QStringLiteral("Location")});
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int column = 1; column < 4; ++column) {
        m_tree->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    }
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
    auto *detailTitle = new QLabel(QStringLiteral("Command"), detail);
    detailTitle->setObjectName(QStringLiteral("SignalLabel"));
    detailLayout->addWidget(detailTitle);
    m_command = new QLabel(QStringLiteral("No entry selected"), detail);
    m_command->setWordWrap(true);
    m_command->setTextInteractionFlags(Qt::TextSelectableByMouse);
    detailLayout->addWidget(m_command);
    outer->addWidget(detail);

    auto *actions = new QHBoxLayout();
    actions->setSpacing(12);
    m_enableButton = new QPushButton(QStringLiteral("Enable"), this);
    m_enableButton->setObjectName(QStringLiteral("GhostButton"));
    m_disableButton = new QPushButton(QStringLiteral("Disable"), this);
    m_disableButton->setObjectName(QStringLiteral("GhostButton"));
    actions->addWidget(m_enableButton);
    actions->addWidget(m_disableButton);
    m_result = new QLabel(this);
    m_result->setObjectName(QStringLiteral("MetricDetail"));
    actions->addWidget(m_result, 1);
    outer->addLayout(actions);

    connect(m_filter, &QLineEdit::textChanged, this, [this]() { applyFilter(); });
    connect(m_tree, &QTreeWidget::itemSelectionChanged, this, [this]() {
        const QTreeWidgetItem *current = m_tree->currentItem();
        m_selectedId = current ? current->data(0, Qt::UserRole).toString() : QString();
        refreshDetail();
    });
    connect(m_tree, &QWidget::customContextMenuRequested, this, &StartupPage::showContextMenu);
    connect(m_enableButton, &QPushButton::clicked, this, [this]() { toggleSelected(true); });
    connect(m_disableButton, &QPushButton::clicked, this, [this]() { toggleSelected(false); });
}

void StartupPage::apply(const MetricsSnapshot &snapshot)
{
    m_snapshot = snapshot;
    m_hasSnapshot = true;
    rebuildTable();
    refreshDetail();
}

void StartupPage::setTheme(const ThemeTokens &theme)
{
    m_theme = theme;
    if (m_hasSnapshot) {
        rebuildTable();
        refreshDetail();
    }
}

namespace {

QString stateText(StartupState state)
{
    switch (state) {
    case StartupState::Enabled:
        return QStringLiteral("Enabled");
    case StartupState::Disabled:
        return QStringLiteral("Disabled");
    case StartupState::Unknown:
        break;
    }
    return QStringLiteral("Unknown");
}

} // namespace

void StartupPage::rebuildTable()
{
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    for (auto it = m_pendingSince.begin(); it != m_pendingSince.end();) {
        if (nowMs - it.value() > 15000) {
            m_pending.remove(it.key());
            it = m_pendingSince.erase(it);
        } else {
            ++it;
        }
    }
    QStringList settled;
    for (auto it = m_pending.begin(); it != m_pending.end(); ++it) {
        for (const StartupEntry &entry : m_snapshot.startupEntries) {
            if (entry.id == it.key() && entry.state == it.value()) {
                settled.append(it.key());
                break;
            }
        }
    }
    for (const QString &id : settled) {
        m_pending.remove(id);
        m_pendingSince.remove(id);
    }
    m_tree->setSortingEnabled(false);
    m_tree->clear();
    QTreeWidgetItem *selected = nullptr;
    for (const StartupEntry &entry : m_snapshot.startupEntries) {
        const StartupState state = m_pending.value(entry.id, entry.state);
        auto *item = new QTreeWidgetItem();
        item->setText(0, entry.name);
        item->setData(0, Qt::UserRole, entry.id);
        item->setText(1, stateText(state));
        item->setForeground(1, state == StartupState::Enabled ? m_theme.cpu : m_theme.textMuted);
        item->setText(2, entry.scope);
        item->setText(3, entry.location);
        m_tree->addTopLevelItem(item);
        if (entry.id == m_selectedId) {
            selected = item;
        }
    }
    m_tree->setSortingEnabled(true); m_tree->header()->setSortIndicatorShown(false);
    if (selected) {
        m_tree->setCurrentItem(selected);
    }
    applyFilter();
}

void StartupPage::applyFilter()
{
    const QString needle = m_filter->text().trimmed();
    const int total = static_cast<int>(m_snapshot.startupEntries.size());
    if (needle.isEmpty()) {
        QTreeWidgetItemIterator it(m_tree);
        for (; *it; ++it) {
            (*it)->setHidden(false);
        }
        m_counts->setText(QStringLiteral("%1 entries").arg(total));
        return;
    }
    int visible = 0;
    QTreeWidgetItemIterator it(m_tree);
    for (; *it; ++it) {
        QTreeWidgetItem *item = *it;
        const bool match = item->text(0).contains(needle, Qt::CaseInsensitive)
            || item->text(3).contains(needle, Qt::CaseInsensitive);
        item->setHidden(!match);
        if (match) {
            ++visible;
        }
    }
    m_counts->setText(QStringLiteral("%1 of %2").arg(visible).arg(total));
}

const StartupEntry *StartupPage::selectedEntry() const
{
    if (!m_hasSnapshot || m_selectedId.isEmpty()) {
        return nullptr;
    }
    for (const StartupEntry &entry : m_snapshot.startupEntries) {
        if (entry.id == m_selectedId) {
            return &entry;
        }
    }
    return nullptr;
}

void StartupPage::refreshDetail()
{
    const StartupEntry *found = selectedEntry();
    if (!found) {
        m_command->setText(QStringLiteral("No entry selected"));
        m_enableButton->setEnabled(false);
        m_disableButton->setEnabled(false);
        return;
    }
    m_command->setText(found->command.isEmpty() ? QStringLiteral("—") : found->command);
    const StartupState state = m_pending.value(found->id, found->state);
    m_enableButton->setEnabled(state != StartupState::Enabled);
    m_disableButton->setEnabled(state != StartupState::Disabled);
}

void StartupPage::toggleSelected(bool enabled)
{
    const StartupEntry *target = selectedEntry();
    if (!target) {
        return;
    }
    const QString name = target->name;
    const QString id = target->id;
    const ActionResult result = setStartupEnabled(id, enabled);
    if (!result.ok) {
        m_result->setText(result.message);
        return;
    }
    m_result->setText(QStringLiteral("%1 \"%2\".")
                          .arg(enabled ? QStringLiteral("Enabled") : QStringLiteral("Disabled"), name));
    m_pending.insert(id, enabled ? StartupState::Enabled : StartupState::Disabled);
    m_pendingSince.insert(id, QDateTime::currentMSecsSinceEpoch());
    rebuildTable();
    refreshDetail();
}

void StartupPage::showContextMenu(const QPoint &position)
{
    QTreeWidgetItem *item = m_tree->itemAt(position);
    if (item) {
        m_tree->setCurrentItem(item);
    }
    QMenu menu(this);
    const bool hasSelection = selectedEntry() != nullptr;
    QAction *enableAction = menu.addAction(QStringLiteral("Enable"));
    QAction *disableAction = menu.addAction(QStringLiteral("Disable"));
    menu.addSeparator();
    QAction *copyNameAction = menu.addAction(QStringLiteral("Copy Name"));
    QAction *copyCommandAction = menu.addAction(QStringLiteral("Copy Command"));
    for (QAction *action : {enableAction, disableAction, copyNameAction, copyCommandAction}) {
        action->setEnabled(hasSelection);
    }
    connect(enableAction, &QAction::triggered, this, [this]() { toggleSelected(true); });
    connect(disableAction, &QAction::triggered, this, [this]() { toggleSelected(false); });
    connect(copyNameAction, &QAction::triggered, this, [this]() {
        if (const StartupEntry *target = selectedEntry()) {
            QGuiApplication::clipboard()->setText(target->name);
        }
    });
    connect(copyCommandAction, &QAction::triggered, this, [this]() {
        if (const StartupEntry *target = selectedEntry()) {
            QGuiApplication::clipboard()->setText(target->command);
        }
    });
    menu.exec(m_tree->viewport()->mapToGlobal(position));
}

} // namespace tmog::ui
