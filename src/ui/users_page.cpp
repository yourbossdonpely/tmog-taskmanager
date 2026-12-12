#include "ui/users_page.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

namespace tmog::ui {

namespace {

class UsersRowItem : public QTreeWidgetItem
{
public:
    using QTreeWidgetItem::QTreeWidgetItem;

    bool operator<(const QTreeWidgetItem &other) const override
    {
        const int column = treeWidget() ? treeWidget()->sortColumn() : 0;
        const QVariant mine = data(column, Qt::UserRole + 1);
        const QVariant theirs = other.data(column, Qt::UserRole + 1);
        if (mine.isValid() && theirs.isValid()) {
            return mine.toDouble() < theirs.toDouble();
        }
        return text(column).toLower() < other.text(column).toLower();
    }
};

QLabel *sectionLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("SignalLabel"));
    return label;
}

QString sessionKey(const SessionInfo &session)
{
    return QStringLiteral("%1|%2|%3")
        .arg(session.user, session.sessionName)
        .arg(session.loginWallMs);
}

QString sessionUserText(const SessionInfo &session)
{
    if (session.domain.isEmpty()) {
        return session.user;
    }
    return session.domain + QLatin1Char('\\') + session.user;
}

} // namespace

UsersPage::UsersPage(QWidget *parent)
    : QWidget(parent)
    , m_theme(themeById(QStringLiteral("dark")))
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(22, 0, 16, 18);
    outer->setSpacing(12);

    auto *toolbar = new QHBoxLayout();
    toolbar->setSpacing(12);
    m_filter = new QLineEdit(this);
    m_filter->setPlaceholderText(QStringLiteral("Filter sessions and accounts"));
    m_filter->setClearButtonEnabled(true);
    toolbar->addWidget(m_filter, 1);
    m_counts = new QLabel(QStringLiteral("—"), this);
    m_counts->setObjectName(QStringLiteral("MetricDetail"));
    toolbar->addWidget(m_counts);
    outer->addLayout(toolbar);

    outer->addWidget(sectionLabel(QStringLiteral("Active sessions"), this));
    m_sessions = new QTreeWidget(this);
    m_sessions->setObjectName(QStringLiteral("ProcessTree"));
    m_sessions->setColumnCount(5);
    m_sessions->setHeaderLabels({QStringLiteral("User"),
                                 QStringLiteral("Session"),
                                 QStringLiteral("Type"),
                                 QStringLiteral("State"),
                                 QStringLiteral("Login time")});
    m_sessions->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int column = 1; column < 5; ++column) {
        m_sessions->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    }
    m_sessions->header()->setSortIndicatorShown(false);
    m_sessions->setUniformRowHeights(true);
    m_sessions->setSortingEnabled(true); m_sessions->header()->setSortIndicatorShown(false);
    m_sessions->sortByColumn(4, Qt::DescendingOrder);
    m_sessions->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_sessions->setSelectionMode(QAbstractItemView::SingleSelection);
    m_sessions->setContextMenuPolicy(Qt::CustomContextMenu);
    m_sessions->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_sessions->setRootIsDecorated(false);
    outer->addWidget(m_sessions, 1);

    outer->addWidget(sectionLabel(QStringLiteral("Local accounts"), this));
    m_accounts = new QTreeWidget(this);
    m_accounts->setObjectName(QStringLiteral("ProcessTree"));
    m_accounts->setColumnCount(6);
    m_accounts->setHeaderLabels({QStringLiteral("Name"),
                                 QStringLiteral("Full name"),
                                 QStringLiteral("ID"),
                                 QStringLiteral("Status"),
                                 QStringLiteral("Last logon"),
                                 QStringLiteral("Detail")});
    m_accounts->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_accounts->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    for (int column = 2; column < 6; ++column) {
        m_accounts->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    }
    m_accounts->header()->setSortIndicatorShown(false);
    m_accounts->setUniformRowHeights(true);
    m_accounts->setSortingEnabled(true); m_accounts->header()->setSortIndicatorShown(false);
    m_accounts->sortByColumn(0, Qt::AscendingOrder);
    m_accounts->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_accounts->setSelectionMode(QAbstractItemView::SingleSelection);
    m_accounts->setContextMenuPolicy(Qt::CustomContextMenu);
    m_accounts->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_accounts->setRootIsDecorated(false);
    outer->addWidget(m_accounts, 1);

    auto *detail = new QFrame(this);
    detail->setObjectName(QStringLiteral("Card"));
    auto *detailLayout = new QVBoxLayout(detail);
    detailLayout->setContentsMargins(18, 12, 18, 12);
    detailLayout->setSpacing(4);
    auto *detailTitle = new QLabel(QStringLiteral("Selected user"), detail);
    detailTitle->setObjectName(QStringLiteral("SignalLabel"));
    detailLayout->addWidget(detailTitle);
    m_detail = new QLabel(QStringLiteral("No user selected"), detail);
    m_detail->setWordWrap(true);
    m_detail->setTextInteractionFlags(Qt::TextSelectableByMouse);
    detailLayout->addWidget(m_detail);
    outer->addWidget(detail);

    connect(m_filter, &QLineEdit::textChanged, this, [this]() { applyFilter(); });
    connect(m_sessions, &QTreeWidget::itemSelectionChanged, this, [this]() {
        if (m_updatingSelection) {
            return;
        }
        const QTreeWidgetItem *current = m_sessions->currentItem();
        m_selectedSession =
            current ? current->data(0, Qt::UserRole).toString() : QString();
        if (!m_selectedSession.isEmpty()) {
            m_detailFromSessions = true;
            m_updatingSelection = true;
            m_accounts->setCurrentItem(nullptr);
            m_selectedAccount.clear();
            m_updatingSelection = false;
        }
        refreshDetail();
    });
    connect(m_accounts, &QTreeWidget::itemSelectionChanged, this, [this]() {
        if (m_updatingSelection) {
            return;
        }
        const QTreeWidgetItem *current = m_accounts->currentItem();
        m_selectedAccount =
            current ? current->data(0, Qt::UserRole).toString() : QString();
        if (!m_selectedAccount.isEmpty()) {
            m_detailFromSessions = false;
            m_updatingSelection = true;
            m_sessions->setCurrentItem(nullptr);
            m_selectedSession.clear();
            m_updatingSelection = false;
        }
        refreshDetail();
    });
    connect(m_sessions, &QWidget::customContextMenuRequested, this,
            &UsersPage::showSessionMenu);
    connect(m_accounts, &QWidget::customContextMenuRequested, this,
            &UsersPage::showAccountMenu);
}

void UsersPage::apply(const MetricsSnapshot &snapshot)
{
    m_snapshot = snapshot;
    m_hasSnapshot = true;
    rebuildTables();
    refreshDetail();
}

void UsersPage::setTheme(const ThemeTokens &theme)
{
    m_theme = theme;
}

void UsersPage::rebuildTables()
{
    rebuildSessions();
    rebuildAccounts();
    applyFilter();
}

void UsersPage::rebuildSessions()
{
    m_sessions->setSortingEnabled(false);
    m_sessions->clear();
    QTreeWidgetItem *selected = nullptr;
    for (const SessionInfo &session : m_snapshot.sessions) {
        auto *item = new UsersRowItem();
        item->setText(0, sessionUserText(session));
        item->setText(1,
                      session.sessionName.isEmpty() ? QStringLiteral("—")
                                                  : session.sessionName);
        item->setText(2, session.sessionType);
        item->setText(3, session.state);
        item->setText(4, formatStartTime(session.loginWallMs));
        item->setData(0, Qt::UserRole, sessionKey(session));
        item->setData(4, Qt::UserRole + 1, static_cast<double>(session.loginWallMs));
        item->setTextAlignment(4, Qt::AlignRight | Qt::AlignVCenter);
        m_sessions->addTopLevelItem(item);
        if (sessionKey(session) == m_selectedSession) {
            selected = item;
        }
    }
    m_sessions->setSortingEnabled(true); m_sessions->header()->setSortIndicatorShown(false);
    if (selected) {
        m_updatingSelection = true;
        m_sessions->setCurrentItem(selected);
        m_updatingSelection = false;
    }
}

void UsersPage::rebuildAccounts()
{
    m_accounts->setSortingEnabled(false);
    m_accounts->clear();
    QTreeWidgetItem *selected = nullptr;
    for (const UserInfo &user : m_snapshot.users) {
        auto *item = new UsersRowItem();
        item->setText(0, user.name);
        item->setText(1, user.fullName.isEmpty() ? QStringLiteral("—") : user.fullName);
        item->setText(2, user.idText);
        item->setText(3, user.status);
        item->setText(4, formatStartTime(user.lastLogonWallMs));
        item->setText(5, user.detail.isEmpty() ? QStringLiteral("—") : user.detail);
        item->setData(0, Qt::UserRole, user.name);
        item->setData(2, Qt::UserRole + 1, static_cast<double>(user.idSort));
        item->setData(3, Qt::UserRole + 1, static_cast<double>(user.statusRank));
        item->setData(4, Qt::UserRole + 1,
                      static_cast<double>(user.lastLogonWallMs));
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(4, Qt::AlignRight | Qt::AlignVCenter);
        m_accounts->addTopLevelItem(item);
        if (user.name == m_selectedAccount) {
            selected = item;
        }
    }
    m_accounts->setSortingEnabled(true); m_accounts->header()->setSortIndicatorShown(false);
    if (selected) {
        m_updatingSelection = true;
        m_accounts->setCurrentItem(selected);
        m_updatingSelection = false;
    }
}

void UsersPage::applyFilter()
{
    const QString needle = m_filter->text().trimmed();
    for (QTreeWidget *tree : {m_sessions, m_accounts}) {
        QTreeWidgetItemIterator it(tree);
        for (; *it; ++it) {
            QTreeWidgetItem *item = *it;
            if (needle.isEmpty()) {
                item->setHidden(false);
                continue;
            }
            bool match = false;
            for (int column = 0; column < item->columnCount(); ++column) {
                if (item->text(column).contains(needle, Qt::CaseInsensitive)) {
                    match = true;
                    break;
                }
            }
            item->setHidden(!match);
        }
    }
    updateCounts();
}

void UsersPage::updateCounts()
{
    const int sessionCount = static_cast<int>(m_snapshot.sessions.size());
    const int accountCount = static_cast<int>(m_snapshot.users.size());
    QString sessionsPart;
    if (!m_snapshot.sessionsError.isEmpty()) {
        sessionsPart =
            QStringLiteral("sessions unavailable: %1").arg(m_snapshot.sessionsError);
    } else if (sessionCount == 0) {
        sessionsPart = QStringLiteral("No sessions");
    } else {
        sessionsPart = QStringLiteral("%1 sessions").arg(sessionCount);
    }
    QString accountsPart;
    if (!m_snapshot.usersError.isEmpty()) {
        accountsPart =
            QStringLiteral("accounts unavailable: %1").arg(m_snapshot.usersError);
    } else if (accountCount == 0) {
        accountsPart = QStringLiteral("No accounts");
    } else {
        accountsPart = QStringLiteral("%1 accounts").arg(accountCount);
    }
    if (m_filter->text().trimmed().isEmpty()) {
        m_counts->setText(QStringLiteral("%1 · %2").arg(sessionsPart, accountsPart));
        return;
    }
    int visibleSessions = 0;
    QTreeWidgetItemIterator sit(m_sessions);
    for (; *sit; ++sit) {
        if (!(*sit)->isHidden()) {
            ++visibleSessions;
        }
    }
    int visibleAccounts = 0;
    QTreeWidgetItemIterator ait(m_accounts);
    for (; *ait; ++ait) {
        if (!(*ait)->isHidden()) {
            ++visibleAccounts;
        }
    }
    m_counts->setText(QStringLiteral("%1 of %2 sessions · %3 of %4 accounts")
                          .arg(visibleSessions)
                          .arg(sessionCount)
                          .arg(visibleAccounts)
                          .arg(accountCount));
}

const SessionInfo *UsersPage::selectedSession() const
{
    if (!m_hasSnapshot || m_selectedSession.isEmpty()) {
        return nullptr;
    }
    for (const SessionInfo &session : m_snapshot.sessions) {
        if (sessionKey(session) == m_selectedSession) {
            return &session;
        }
    }
    return nullptr;
}

const UserInfo *UsersPage::selectedAccount() const
{
    if (!m_hasSnapshot || m_selectedAccount.isEmpty()) {
        return nullptr;
    }
    for (const UserInfo &user : m_snapshot.users) {
        if (user.name == m_selectedAccount) {
            return &user;
        }
    }
    return nullptr;
}

void UsersPage::refreshDetail()
{
    if (m_detailFromSessions) {
        if (const SessionInfo *found = selectedSession()) {
            m_detail->setText(
                QStringLiteral("%1 — %2 session '%3', %4 since %5")
                    .arg(sessionUserText(*found),
                         found->sessionType,
                         found->sessionName.isEmpty() ? QStringLiteral("—")
                                                    : found->sessionName,
                         found->state.toLower(),
                         formatStartTime(found->loginWallMs)));
            return;
        }
    } else if (const UserInfo *found = selectedAccount()) {
        const QString full = found->fullName.isEmpty()
            ? found->name
            : QStringLiteral("%1 (%2)").arg(found->name, found->fullName);
        m_detail->setText(
            QStringLiteral("%1 — %2 · %3 · last logon %4%5")
                .arg(full,
                     found->idText,
                     found->status.toLower(),
                     formatStartTime(found->lastLogonWallMs),
                     found->detail.isEmpty()
                         ? QString()
                         : QStringLiteral(" · %1").arg(found->detail)));
        return;
    }
    m_detail->setText(QStringLiteral("No user selected"));
}

void UsersPage::showSessionMenu(const QPoint &position)
{
    QTreeWidgetItem *item = m_sessions->itemAt(position);
    if (item) {
        m_sessions->setCurrentItem(item);
    }
    QMenu menu(this);
    QAction *copyRowAction = menu.addAction(QStringLiteral("Copy Row"));
    copyRowAction->setEnabled(selectedSession() != nullptr);
    connect(copyRowAction, &QAction::triggered, this, [this]() {
        if (const SessionInfo *session = selectedSession()) {
            QGuiApplication::clipboard()->setText(
                QStringLiteral("%1\t%2\t%3\t%4\t%5")
                    .arg(sessionUserText(*session),
                         session->sessionName,
                         session->sessionType,
                         session->state,
                         formatStartTime(session->loginWallMs)));
        }
    });
    menu.exec(m_sessions->viewport()->mapToGlobal(position));
}

void UsersPage::showAccountMenu(const QPoint &position)
{
    QTreeWidgetItem *item = m_accounts->itemAt(position);
    if (item) {
        m_accounts->setCurrentItem(item);
    }
    QMenu menu(this);
    QAction *copyRowAction = menu.addAction(QStringLiteral("Copy Row"));
    copyRowAction->setEnabled(selectedAccount() != nullptr);
    connect(copyRowAction, &QAction::triggered, this, [this]() {
        if (const UserInfo *user = selectedAccount()) {
            QGuiApplication::clipboard()->setText(
                QStringLiteral("%1\t%2\t%3\t%4\t%5\t%6")
                    .arg(user->name,
                         user->fullName,
                         user->idText,
                         user->status,
                         formatStartTime(user->lastLogonWallMs),
                         user->detail));
        }
    });
    menu.exec(m_accounts->viewport()->mapToGlobal(position));
}

} // namespace tmog::ui
