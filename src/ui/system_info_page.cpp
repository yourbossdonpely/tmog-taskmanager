#include "ui/system_info_page.h"

#include <QFormLayout>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QClipboard>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QStringList>
#include <QVBoxLayout>

namespace tmog::ui {

namespace {

QLabel *label(const QString &text, const char *style, QWidget *parent)
{
    auto *widget = new QLabel(text, parent);
    widget->setObjectName(QString::fromLatin1(style));
    widget->setWordWrap(true);
    return widget;
}

QLabel *valueLabel(QWidget *parent)
{
    auto *value = new QLabel(QStringLiteral("—"), parent);
    value->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return value;
}

QFrame *card(QWidget *parent, QVBoxLayout **layoutOut, const QString &title)
{
    auto *frame = new QFrame(parent);
    frame->setObjectName(QStringLiteral("Card"));
    auto *layout = new QVBoxLayout(frame);
    layout->setContentsMargins(18, 14, 18, 12);
    layout->setSpacing(8);
    layout->addWidget(label(title, "CardTitle", frame));
    if (layoutOut) {
        *layoutOut = layout;
    }
    return frame;
}

} // namespace

SystemInfoPage::SystemInfoPage(QWidget *parent)
    : QWidget(parent)
    , m_theme(themeById(QStringLiteral("dark")))
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    auto *scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("ScrollViewport"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll = scroll;
    outer->addWidget(scroll);

    auto *content = new QWidget(scroll);
    scroll->setWidget(content);
    auto *layout = new QVBoxLayout(content);
    layout->setContentsMargins(22, 0, 16, 18);
    layout->setSpacing(12);

    auto *toolbar = new QHBoxLayout();
    toolbar->setSpacing(12);
    toolbar->addStretch(1);
    auto *copyButton = new QPushButton(QStringLiteral("Copy summary"), content);
    copyButton->setObjectName(QStringLiteral("GhostButton"));
    connect(copyButton, &QPushButton::clicked, this, &SystemInfoPage::copySummary);
    toolbar->addWidget(copyButton);
    layout->addLayout(toolbar);

    QVBoxLayout *osLayout = nullptr;
    auto *osCard = card(content, &osLayout, QStringLiteral("Operating system"));
    auto *osForm = new QFormLayout();
    osForm->setHorizontalSpacing(12);
    osForm->setVerticalSpacing(4);
    m_osName = valueLabel(osCard);
    osForm->addRow(QStringLiteral("OS"), m_osName);
    m_kernel = valueLabel(osCard);
    osForm->addRow(QStringLiteral("Kernel"), m_kernel);
    m_arch = valueLabel(osCard);
    osForm->addRow(QStringLiteral("Architecture"), m_arch);
    m_hostname = valueLabel(osCard);
    osForm->addRow(QStringLiteral("Host"), m_hostname);
    m_uptime = valueLabel(osCard);
    osForm->addRow(QStringLiteral("Uptime"), m_uptime);
    m_boot = valueLabel(osCard);
    osForm->addRow(QStringLiteral("Boot time"), m_boot);
    osLayout->addLayout(osForm);

    QVBoxLayout *cpuLayout = nullptr;
    auto *cpuCard = card(content, &cpuLayout, QStringLiteral("Processor"));
    auto *cpuForm = new QFormLayout();
    cpuForm->setHorizontalSpacing(12);
    cpuForm->setVerticalSpacing(4);
    m_cpuModel = valueLabel(cpuCard);
    cpuForm->addRow(QStringLiteral("Model"), m_cpuModel);
    m_cpuLogical = valueLabel(cpuCard);
    cpuForm->addRow(QStringLiteral("Logical"), m_cpuLogical);
    m_cpuPhysical = valueLabel(cpuCard);
    cpuForm->addRow(QStringLiteral("Physical"), m_cpuPhysical);
    m_cpuTopology = valueLabel(cpuCard);
    cpuForm->addRow(QStringLiteral("Topology"), m_cpuTopology);
    cpuLayout->addLayout(cpuForm);

    QVBoxLayout *memoryLayout = nullptr;
    auto *memoryCard = card(content, &memoryLayout, QStringLiteral("Memory"));
    auto *memoryForm = new QFormLayout();
    memoryForm->setHorizontalSpacing(12);
    memoryForm->setVerticalSpacing(4);
    m_memTotal = valueLabel(memoryCard);
    memoryForm->addRow(QStringLiteral("Total RAM"), m_memTotal);
    m_swapTotal = valueLabel(memoryCard);
    memoryForm->addRow(QStringLiteral("Swap total"), m_swapTotal);
    memoryLayout->addLayout(memoryForm);

    QVBoxLayout *gpuLayout = nullptr;
    auto *gpuCard = card(content, &gpuLayout, QStringLiteral("Graphics"));
    m_gpuForm = new QFormLayout();
    m_gpuForm->setHorizontalSpacing(12);
    m_gpuForm->setVerticalSpacing(4);
    gpuLayout->addLayout(m_gpuForm);

    // 2x2 grid so every card is on screen at once, even at minimum height.
    auto *grid = new QGridLayout();
    grid->setSpacing(12);
    grid->addWidget(osCard, 0, 0);
    grid->addWidget(cpuCard, 0, 1);
    grid->addWidget(memoryCard, 1, 0);
    grid->addWidget(gpuCard, 1, 1);
    grid->setRowStretch(0, 1);
    grid->setRowStretch(1, 1);
    layout->addLayout(grid, 1);
}

void SystemInfoPage::apply(const MetricsSnapshot &snapshot)
{
    m_snapshot = snapshot;
    m_hasSnapshot = true;
    refresh();
}

void SystemInfoPage::setScrollEnabled(bool enabled)
{
    if (!m_scroll) {
        return;
    }
    const auto policy = enabled ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff;
    m_scroll->setVerticalScrollBarPolicy(policy);
    m_scroll->setHorizontalScrollBarPolicy(policy);
}

void SystemInfoPage::setTheme(const ThemeTokens &theme)
{
    m_theme = theme;
    if (m_hasSnapshot) {
        refresh();
    }
}

void SystemInfoPage::refresh()
{
    const SystemInfoSnapshot &sys = m_snapshot.systemInfo;
    m_osName->setText(sys.osName.isEmpty() ? QStringLiteral("—") : sys.osName);
    m_kernel->setText(sys.kernel.isEmpty() ? QStringLiteral("—") : sys.kernel);
    m_arch->setText(sys.arch.isEmpty() ? QStringLiteral("—") : sys.arch);
    m_hostname->setText(sys.hostname.isEmpty() ? QStringLiteral("—") : sys.hostname);
    m_uptime->setText(m_snapshot.uptimeSeconds > 0
                          ? formatDuration(static_cast<qint64>(m_snapshot.uptimeSeconds) * 1000)
                          : QStringLiteral("—"));
    m_boot->setText(formatStartTime(m_snapshot.bootWallMs));
    m_cpuModel->setText(sys.cpu.model.isEmpty() ? QStringLiteral("—") : sys.cpu.model);
    m_cpuLogical->setText(
        sys.cpu.logical > 0 ? QString::number(sys.cpu.logical) : QStringLiteral("—"));
    m_cpuPhysical->setText(
        sys.cpu.physical > 0 ? QString::number(sys.cpu.physical) : QStringLiteral("—"));
    m_cpuTopology->setText(sys.cpu.topology.isEmpty() ? QStringLiteral("—") : sys.cpu.topology);
    m_memTotal->setText(m_snapshot.memoryTotalBytes > 0 ? formatBytes(m_snapshot.memoryTotalBytes)
                                                        : QStringLiteral("—"));
    m_swapTotal->setText(sys.swapTotal > 0 ? formatBytes(sys.swapTotal) : QStringLiteral("None"));
    QString signature;
    for (const GpuInfo &gpu : sys.gpus) {
        signature += gpu.name + QLatin1Char('|') + gpu.detail + QLatin1Char(';');
    }
    if (signature != m_gpuSignature) {
        m_gpuSignature = signature;
        QLayoutItem *child = nullptr;
        while ((child = m_gpuForm->takeAt(0)) != nullptr) {
            delete child->widget();
            delete child;
        }
        if (sys.gpus.isEmpty()) {
            m_gpuForm->addRow(new QLabel(QStringLiteral("No display adapters enumerated"), this));
        } else {
            for (const GpuInfo &gpu : sys.gpus) {
                auto *value = new QLabel(gpu.detail.isEmpty() ? QStringLiteral("—") : gpu.detail,
                                          this);
                value->setTextInteractionFlags(Qt::TextSelectableByMouse);
                m_gpuForm->addRow(gpu.name, value);
            }
        }
    }
}

void SystemInfoPage::copySummary() const
{
    if (!m_hasSnapshot) {
        return;
    }
    const SystemInfoSnapshot &sys = m_snapshot.systemInfo;
    const QString dash = QStringLiteral("—");
    QStringList lines;
    lines.append(QStringLiteral("TaskManagerOG — system summary"));
    lines.append(QStringLiteral("OS: %1 (%2)")
                     .arg(sys.osName.isEmpty() ? dash : sys.osName,
                          sys.arch.isEmpty() ? dash : sys.arch));
    lines.append(QStringLiteral("Kernel: %1").arg(sys.kernel.isEmpty() ? dash : sys.kernel));
    lines.append(QStringLiteral("Host: %1").arg(sys.hostname.isEmpty() ? dash : sys.hostname));
    lines.append(
        QStringLiteral("Uptime: %1 (boot %2)")
            .arg(m_snapshot.uptimeSeconds > 0
                     ? formatDuration(static_cast<qint64>(m_snapshot.uptimeSeconds) * 1000)
                     : dash)
            .arg(formatStartTime(m_snapshot.bootWallMs)));
    lines.append(QStringLiteral("CPU: %1").arg(sys.cpu.model.isEmpty() ? dash : sys.cpu.model));
    lines.append(QStringLiteral("Cores: %1 logical / %2 physical (%3)")
                     .arg(sys.cpu.logical > 0 ? QString::number(sys.cpu.logical) : dash)
                     .arg(sys.cpu.physical > 0 ? QString::number(sys.cpu.physical) : dash)
                     .arg(sys.cpu.topology.isEmpty() ? dash : sys.cpu.topology));
    lines.append(
        QStringLiteral("Memory: %1 · swap %2")
            .arg(m_snapshot.memoryTotalBytes > 0 ? formatBytes(m_snapshot.memoryTotalBytes) : dash)
            .arg(sys.swapTotal > 0 ? formatBytes(sys.swapTotal) : QStringLiteral("none")));
    lines.append(QStringLiteral("GPUs:"));
    if (sys.gpus.isEmpty()) {
        lines.append(QStringLiteral("  (none enumerated)"));
    }
    for (const GpuInfo &gpu : sys.gpus) {
        lines.append(QStringLiteral("  - %1%2")
                         .arg(gpu.name)
                         .arg(gpu.detail.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(gpu.detail)));
    }
    QGuiApplication::clipboard()->setText(lines.join(QChar('\n')));
}

} // namespace tmog::ui
