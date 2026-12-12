#include "ui/installed_apps_page.h"

#include "core/app_actions.h"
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

AppWorker::AppWorker(QObject *parent)
    : QObject(parent)
{
}

void AppWorker::run(const QString &name, const QString &token)
{
    const ActionResult result = uninstallApp(name, token);
    emit finished(result.ok, result.message, name);
}

namespace {

class AppsRowItem : public QTreeWidgetItem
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

} // namespace

InstalledAppsPage::InstalledAppsPage(QWidget *parent)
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
    m_uninstallButton = new QPushButton(QStringLiteral("Uninstall"), this);
    m_uninstallButton->setObjectName(QStringLiteral("GhostButton"));
    toolbar->addWidget(m_uninstallButton);
    m_counts = new QLabel(QStringLiteral("—"), this);
    m_counts->setObjectName(QStringLiteral("MetricDetail"));
    toolbar->addWidget(m_counts);
    outer->addLayout(toolbar);

    m_tree = new QTreeWidget(this);
    m_tree->setObjectName(QStringLiteral("ProcessTree"));
    m_tree->setColumnCount(6);
    m_tree->setHeaderLabels({QStringLiteral("Name"),
                             QStringLiteral("Version"),
                             QStringLiteral("Publisher"),
                             QStringLiteral("Size"),
                             QStringLiteral("Installed"),
                             QStringLiteral("Location")});
    // Name, Publisher and Location share the flexible width so long names
    // elide instead of pushing the trailing columns out of view.
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(5, QHeaderView::Stretch);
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
    detailLayout->addWidget(sectionLabel(QStringLiteral("Selected application"), detail));
    m_detail = new QLabel(QStringLiteral("No application selected"), detail);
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
        updateButtons();
        refreshDetail();
    });
    connect(m_tree, &QWidget::customContextMenuRequested, this,
            &InstalledAppsPage::showContextMenu);
    connect(m_uninstallButton, &QPushButton::clicked, this,
            &InstalledAppsPage::requestUninstall);
    updateButtons();
}

// Uninstalls run on a thread that is created on first use, so a page that is
// only being viewed never holds a worker thread.
void InstalledAppsPage::ensureWorker()
{
    if (m_thread) {
        return;
    }
    m_thread = new QThread(this);
    m_worker = new AppWorker();
    m_worker->moveToThread(m_thread);
    connect(this, &InstalledAppsPage::runRequested, m_worker, &AppWorker::run);
    connect(m_worker, &AppWorker::finished, this, &InstalledAppsPage::onWorkerFinished);
    m_thread->start();
}

InstalledAppsPage::~InstalledAppsPage()
{
    if (m_thread) {
        m_thread->quit();
        if (!m_thread->wait(130000)) {
            m_thread->terminate();
            m_thread->wait();
        }
    }
    delete m_worker;
}

void InstalledAppsPage::apply(const MetricsSnapshot &snapshot)
{
    m_snapshot = snapshot;
    m_hasSnapshot = true;
    rebuildTable();
    refreshDetail();
    refreshAudit();
}

void InstalledAppsPage::setTheme(const ThemeTokens &theme)
{
    m_theme = theme;
}

void InstalledAppsPage::requestUninstall()
{
    const InstalledApp *target = selectedApp();
    if (!target || m_working || !target->canUninstall) {
        return;
    }
    const QString what = target->version.isEmpty()
        ? target->name
        : QStringLiteral("%1 %2").arg(target->name, target->version);
    if (QMessageBox::question(this,
                              QStringLiteral("Uninstall application?"),
                              QStringLiteral("Uninstall '%1'? This cannot be undone.")
                                  .arg(what))
        != QMessageBox::Yes) {
        return;
    }
    ensureWorker();
    m_working = true;
    updateButtons();
    m_counts->setText(QStringLiteral("Uninstalling '%1'…").arg(target->name));
    emit runRequested(target->name, target->uninstallToken);
}

void InstalledAppsPage::onWorkerFinished(bool ok, const QString &message, const QString &name)
{
    m_working = false;
    refreshAudit();
    if (!ok) {
        QMessageBox::warning(this,
                             QStringLiteral("Uninstall failed"),
                             QStringLiteral("'%1': %2").arg(name, message));
    }
    updateButtons();
    emit appsChanged();
}

void InstalledAppsPage::rebuildTable()
{
    m_tree->setSortingEnabled(false);
    m_tree->clear();
    QTreeWidgetItem *selected = nullptr;
    m_totalBytes = 0;
    for (const InstalledApp &app : m_snapshot.apps) {
        auto *item = new AppsRowItem();
        item->setText(0, app.name);
        item->setText(1, app.version.isEmpty() ? QStringLiteral("—") : app.version);
        item->setText(2, app.publisher.isEmpty() ? QStringLiteral("—") : app.publisher);
        item->setText(3, app.sizeKnown ? formatBytes(app.sizeBytes) : QStringLiteral("—"));
        item->setText(4,
                      app.installDate.isEmpty() ? QStringLiteral("—") : app.installDate);
        item->setText(5, app.location.isEmpty() ? QStringLiteral("—") : app.location);
        item->setData(0, Qt::UserRole, app.name);
        // Unknown sizes sort after every known size.
        item->setData(3,
                      Qt::UserRole + 1,
                      app.sizeKnown ? static_cast<double>(app.sizeBytes) : 9.0e18);
        item->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
        m_tree->addTopLevelItem(item);
        if (app.sizeKnown) {
            m_totalBytes += app.sizeBytes;
        }
        if (app.name == m_selectedName) {
            selected = item;
        }
    }
    m_tree->setSortingEnabled(true); m_tree->header()->setSortIndicatorShown(false);
    if (selected) {
        m_tree->setCurrentItem(selected);
    }
    applyFilter();
}

void InstalledAppsPage::applyFilter()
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

void InstalledAppsPage::updateCounts()
{
    if (m_working) {
        return;
    }
    const int total = static_cast<int>(m_snapshot.apps.size());
    if (!m_snapshot.appsError.isEmpty()) {
        m_counts->setText(
            QStringLiteral("apps unavailable: %1").arg(m_snapshot.appsError));
        return;
    }
    if (m_filter->text().trimmed().isEmpty()) {
        if (total == 0) {
            m_counts->setText(QStringLiteral("No applications"));
        } else {
            m_counts->setText(QStringLiteral("%1 apps · %2")
                                  .arg(total)
                                  .arg(formatBytes(m_totalBytes)));
        }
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

const InstalledApp *InstalledAppsPage::selectedApp() const
{
    if (!m_hasSnapshot || m_selectedName.isEmpty()) {
        return nullptr;
    }
    for (const InstalledApp &app : m_snapshot.apps) {
        if (app.name == m_selectedName) {
            return &app;
        }
    }
    return nullptr;
}

void InstalledAppsPage::refreshDetail()
{
    const InstalledApp *found = selectedApp();
    if (!found) {
        m_detail->setText(QStringLiteral("No application selected"));
        return;
    }
    QStringList parts;
    parts.append(found->version.isEmpty()
                     ? found->name
                     : QStringLiteral("%1 %2").arg(found->name, found->version));
    if (!found->publisher.isEmpty()) {
        parts.append(found->publisher);
    }
    if (found->sizeKnown) {
        parts.append(formatBytes(found->sizeBytes));
    }
    if (!found->installDate.isEmpty()) {
        parts.append(QStringLiteral("installed %1").arg(found->installDate));
    }
    if (!found->location.isEmpty()) {
        parts.append(found->location);
    }
    if (!found->canUninstall) {
        parts.append(QStringLiteral("no uninstaller registered"));
    }
    m_detail->setText(parts.join(QStringLiteral(" · ")));
}

void InstalledAppsPage::refreshAudit()
{
    m_audit->setText(auditSummary(4));
}

void InstalledAppsPage::updateButtons()
{
    const InstalledApp *target = selectedApp();
    const bool enabled = target != nullptr && !m_working && target->canUninstall;
    m_uninstallButton->setEnabled(enabled);
    if (!target) {
        m_uninstallButton->setToolTip(QStringLiteral("Select an application."));
    } else if (m_working) {
        m_uninstallButton->setToolTip(QStringLiteral("An uninstall is already running."));
    } else if (!target->canUninstall) {
        m_uninstallButton->setToolTip(QStringLiteral("No uninstaller registered."));
    } else {
        m_uninstallButton->setToolTip(QString());
    }
}

void InstalledAppsPage::showContextMenu(const QPoint &position)
{
    QTreeWidgetItem *item = m_tree->itemAt(position);
    if (item) {
        m_tree->setCurrentItem(item);
    }
    QMenu menu(this);
    QAction *uninstallAction = menu.addAction(QStringLiteral("Uninstall"));
    uninstallAction->setEnabled(m_uninstallButton->isEnabled());
    menu.addSeparator();
    QAction *copyRowAction = menu.addAction(QStringLiteral("Copy Row"));
    copyRowAction->setEnabled(selectedApp() != nullptr);
    connect(uninstallAction, &QAction::triggered, this,
            &InstalledAppsPage::requestUninstall);
    connect(copyRowAction, &QAction::triggered, this, [this]() {
        if (const InstalledApp *app = selectedApp()) {
            QGuiApplication::clipboard()->setText(
                QStringLiteral("%1\t%2\t%3\t%4\t%5\t%6")
                    .arg(app->name,
                         app->version,
                         app->publisher,
                         app->sizeKnown ? formatBytes(app->sizeBytes)
                                          : QStringLiteral("—"),
                         app->installDate,
                         app->location));
        }
    });
    menu.exec(m_tree->viewport()->mapToGlobal(position));
}

} // namespace tmog::ui
