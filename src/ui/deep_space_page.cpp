#include "ui/deep_space_page.h"

#include "core/metrics.h"
#include "ui/percent_bar.h"

#include <QAction>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMetaObject>
#include <QPushButton>
#include <QStandardPaths>
#include <QThread>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QUrl>
#include <QVBoxLayout>

namespace tmog::ui {

namespace {

// Numeric ordering for the size column, so 9.4 GB never sorts below 900 MB.
class DiskRowItem : public QTreeWidgetItem
{
public:
    using QTreeWidgetItem::QTreeWidgetItem;

    bool operator<(const QTreeWidgetItem &other) const override
    {
        const int column = treeWidget() != nullptr ? treeWidget()->sortColumn() : 0;
        const double mine = data(column, Qt::UserRole + 1).toDouble();
        const double theirs = other.data(column, Qt::UserRole + 1).toDouble();
        return mine < theirs;
    }
};

QString kindLabel(const DiskSpaceEntry &entry)
{
    return entry.directory ? QStringLiteral("Folder") : QStringLiteral("File");
}

} // namespace

DeepSpacePage::DeepSpacePage(QWidget *parent)
    : QWidget(parent)
    , m_theme(themeById(QStringLiteral("dark")))
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(22, 0, 16, 18);
    outer->setSpacing(12);

    auto *toolbar = new QHBoxLayout();
    toolbar->setSpacing(10);
    m_root = new QLineEdit(this);
    m_root->setText(QStandardPaths::writableLocation(QStandardPaths::HomeLocation));
    m_root->setPlaceholderText(QStringLiteral("Folder to scan"));
    m_root->setClearButtonEnabled(true);
    toolbar->addWidget(m_root, 1);

    m_browseButton = new QPushButton(QStringLiteral("Choose…"), this);
    m_browseButton->setObjectName(QStringLiteral("ToolbarButton"));
    toolbar->addWidget(m_browseButton);

    m_scanButton = new QPushButton(QStringLiteral("Scan"), this);
    m_scanButton->setObjectName(QStringLiteral("PrimaryButton"));
    toolbar->addWidget(m_scanButton);

    m_cancelButton = new QPushButton(QStringLiteral("Cancel"), this);
    m_cancelButton->setObjectName(QStringLiteral("ToolbarButton"));
    m_cancelButton->setEnabled(false);
    toolbar->addWidget(m_cancelButton);
    outer->addLayout(toolbar);

    auto *summaryRow = new QHBoxLayout();
    summaryRow->setSpacing(12);
    m_status = new QLabel(QStringLiteral("No scan yet"), this);
    m_status->setObjectName(QStringLiteral("SignalLabel"));
    summaryRow->addWidget(m_status);
    summaryRow->addStretch(1);
    m_summary = new QLabel(QStringLiteral("—"), this);
    m_summary->setObjectName(QStringLiteral("MetricDetail"));
    m_summary->setTextInteractionFlags(Qt::TextSelectableByMouse);
    summaryRow->addWidget(m_summary);
    outer->addLayout(summaryRow);

    m_tree = new QTreeWidget(this);
    m_tree->setObjectName(QStringLiteral("ProcessTree"));
    m_tree->setColumnCount(4);
    m_tree->setHeaderLabels({QStringLiteral("Name"),
                             QStringLiteral("Size"),
                             QStringLiteral("Share"),
                             QStringLiteral("Kind")});
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_tree->setSortingEnabled(true); m_tree->header()->setSortIndicatorShown(false);
    m_tree->sortByColumn(1, Qt::DescendingOrder);
    m_tree->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_tree->setRootIsDecorated(false);
    m_bar = new PercentBarDelegate(m_tree);
    m_bar->setAccent(m_theme.accent);
    m_tree->setItemDelegateForColumn(2, m_bar);
    outer->addWidget(m_tree, 1);

    auto *detail = new QFrame(this);
    detail->setObjectName(QStringLiteral("Card"));
    auto *detailLayout = new QVBoxLayout(detail);
    detailLayout->setContentsMargins(18, 12, 18, 12);
    detailLayout->setSpacing(4);
    auto *detailTitle = new QLabel(QStringLiteral("Selected entry"), detail);
    detailTitle->setObjectName(QStringLiteral("SignalLabel"));
    detailLayout->addWidget(detailTitle);
    m_detail = new QLabel(QStringLiteral("Nothing scanned yet. A scan reads sizes only; "
                                        "no file content leaves this machine."),
                          detail);
    m_detail->setWordWrap(true);
    m_detail->setTextInteractionFlags(Qt::TextSelectableByMouse);
    detailLayout->addWidget(m_detail);
    outer->addWidget(detail);

    connect(m_browseButton, &QPushButton::clicked, this, &DeepSpacePage::browse);
    connect(m_scanButton, &QPushButton::clicked, this, &DeepSpacePage::startScan);
    connect(m_cancelButton, &QPushButton::clicked, this, &DeepSpacePage::cancelScan);
    connect(m_root, &QLineEdit::returnPressed, this, &DeepSpacePage::startScan);
    connect(m_tree, &QTreeWidget::itemSelectionChanged, this, [this]() { refreshDetail(); });
    connect(m_tree,
            &QWidget::customContextMenuRequested,
            this,
            &DeepSpacePage::showContextMenu);
}

DeepSpacePage::~DeepSpacePage()
{
    m_cancel.store(true, std::memory_order_relaxed);
    if (m_thread != nullptr) {
        m_thread->wait(5000);
    }
}

void DeepSpacePage::setTheme(const ThemeTokens &theme)
{
    m_theme = theme;
    if (m_bar) {
        m_bar->setAccent(theme.accent);
    }
    m_tree->viewport()->update();
}

void DeepSpacePage::browse()
{
    const QString start = m_root->text().isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::HomeLocation)
        : m_root->text();
    const QString chosen =
        QFileDialog::getExistingDirectory(this, QStringLiteral("Folder to scan"), start);
    if (!chosen.isEmpty()) {
        m_root->setText(QDir::toNativeSeparators(chosen));
    }
}

void DeepSpacePage::startScan()
{
    if (m_thread != nullptr) {
        return;
    }
    const QString path = QDir::fromNativeSeparators(m_root->text().trimmed());
    QFileInfo info(path);
    if (path.isEmpty() || !info.exists() || !info.isDir()) {
        m_status->setText(QStringLiteral("Choose an existing folder"));
        return;
    }

    m_cancel.store(false, std::memory_order_relaxed);
    m_scanned = false;
    m_tree->clear();
    m_detail->setText(QStringLiteral("Scanning…"));
    m_status->setText(QStringLiteral("Scanning %1").arg(QDir::toNativeSeparators(path)));
    m_summary->setText(QStringLiteral("—"));
    updateButtons();

    m_thread = QThread::create([this, path]() {
        const DeepSpaceResult result = scanDeepSpace(
            path,
            &m_cancel,
            [this](quint64 bytes, quint64 files, const QString &currentDir) {
                if (currentDir.isEmpty()) {
                    return;
                }
                QMetaObject::invokeMethod(
                    this,
                    [this, bytes, files, currentDir]() {
                        m_status->setText(QStringLiteral("Scanning %1 · %2 · %3 files")
                                              .arg(QDir::toNativeSeparators(currentDir),
                                                   formatBytes(bytes))
                                              .arg(files));
                    },
                    Qt::QueuedConnection);
            });
        QMetaObject::invokeMethod(
            this, [this, result]() { showResult(result); }, Qt::QueuedConnection);
    });
    connect(m_thread, &QThread::finished, this, [this]() {
        if (m_thread != nullptr) {
            m_thread->deleteLater();
            m_thread = nullptr;
        }
        updateButtons();
    });
    m_thread->start();
}

void DeepSpacePage::cancelScan()
{
    if (m_thread == nullptr) {
        return;
    }
    m_cancel.store(true, std::memory_order_relaxed);
    m_cancelButton->setEnabled(false);
    m_status->setText(QStringLiteral("Stopping…"));
}

void DeepSpacePage::updateButtons()
{
    const bool running = m_thread != nullptr;
    m_scanButton->setEnabled(!running);
    m_browseButton->setEnabled(!running);
    m_cancelButton->setEnabled(running);
    m_root->setEnabled(!running);
}

void DeepSpacePage::showResult(const DeepSpaceResult &result)
{
    m_result = result;
    m_scanned = result.error.isEmpty();
    m_tree->setSortingEnabled(false);
    m_tree->clear();

    if (!result.error.isEmpty()) {
        m_status->setText(result.error);
        m_summary->setText(QStringLiteral("—"));
        m_detail->setText(result.error);
        m_tree->setSortingEnabled(true); m_tree->header()->setSortIndicatorShown(false);
        return;
    }

    const quint64 largest = result.largest.isEmpty() ? 0 : result.largest.first().bytes;
    for (const DiskSpaceEntry &entry : result.largest) {
        auto *item = new DiskRowItem();
        item->setText(0, entry.name);
        item->setText(1, formatBytes(entry.bytes));
        item->setData(1, Qt::UserRole + 1, static_cast<double>(entry.bytes));
        const double share =
            result.totalBytes > 0 ? static_cast<double>(entry.bytes) / result.totalBytes : 0.0;
        item->setData(2, Qt::UserRole + 1, share);
        item->setText(2, QStringLiteral("%1%").arg(qRound(share * 100.0)));
        item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setText(3, kindLabel(entry));
        item->setData(0, Qt::UserRole, entry.path);
        m_tree->addTopLevelItem(item);
    }
    m_tree->setSortingEnabled(true); m_tree->header()->setSortIndicatorShown(false);
    m_tree->sortByColumn(1, Qt::DescendingOrder);

    m_summary->setText(QStringLiteral("%1 · %2 files · %3 folders")
                           .arg(formatBytes(result.totalBytes))
                           .arg(result.fileCount)
                           .arg(result.folderCount));
    if (result.cancelled) {
        m_status->setText(
            QStringLiteral("Cancelled after %1 ms — partial results").arg(result.durationMs));
    } else {
        QString status = QStringLiteral("Scanned in %1 ms").arg(result.durationMs);
        if (result.skippedCount > 0) {
            status += QStringLiteral(" · %1 entries skipped").arg(result.skippedCount);
        }
        if (largest > 0) {
            status += QStringLiteral(" · largest %1").arg(formatBytes(largest));
        }
        m_status->setText(status);
    }
    refreshDetail();
}

const DiskSpaceEntry *DeepSpacePage::selectedEntry() const
{
    const QTreeWidgetItem *current = m_tree->currentItem();
    if (current == nullptr) {
        return nullptr;
    }
    const QString path = current->data(0, Qt::UserRole).toString();
    for (const DiskSpaceEntry &entry : m_result.largest) {
        if (entry.path == path) {
            return &entry;
        }
    }
    return nullptr;
}

void DeepSpacePage::refreshDetail()
{
    const QTreeWidgetItem *current = m_tree->currentItem();
    if (current == nullptr) {
        m_selectedPath.clear();
        m_detail->setText(m_scanned
                              ? QStringLiteral("Select an entry to see its full path.")
                              : QStringLiteral("Nothing scanned yet. A scan reads sizes only; "
                                               "no file content leaves this machine."));
        return;
    }
    m_selectedPath = current->data(0, Qt::UserRole).toString();
    const DiskSpaceEntry *entry = selectedEntry();
    if (entry == nullptr) {
        m_detail->setText(QDir::toNativeSeparators(m_selectedPath));
        return;
    }
    const double share =
        m_result.totalBytes > 0 ? 100.0 * entry->bytes / m_result.totalBytes : 0.0;
    m_detail->setText(QStringLiteral("%1\n%2 · %3 of the scan · %4")
                          .arg(QDir::toNativeSeparators(entry->path),
                               formatBytes(entry->bytes),
                               QStringLiteral("%1%").arg(share, 0, 'f', 1),
                               kindLabel(*entry)));
}

void DeepSpacePage::showContextMenu(const QPoint &position)
{
    QTreeWidgetItem *item = m_tree->itemAt(position);
    if (item == nullptr) {
        return;
    }
    m_tree->setCurrentItem(item);
    const QString path = item->data(0, Qt::UserRole).toString();
    QMenu menu(this);
    QAction *copyPath = menu.addAction(QStringLiteral("Copy path"));
    QAction *reveal = menu.addAction(QStringLiteral("Show containing folder"));
    QAction *chosen = menu.exec(m_tree->viewport()->mapToGlobal(position));
    if (chosen == copyPath) {
        QGuiApplication::clipboard()->setText(path);
    } else if (chosen == reveal) {
        const QFileInfo info(path);
        QDesktopServices::openUrl(
            QUrl::fromLocalFile(info.isDir() ? info.absoluteFilePath()
                                             : info.absolutePath()));
    }
}

} // namespace tmog::ui
