#include "ui/performance_page.h"

#include "ui/core_grid.h"
#include "ui/history_chart.h"
#include "ui/icons.h"
#include "ui/reading_style.h"

#include <QDateTime>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QScrollArea>
#include <QStyle>
#include <QVBoxLayout>

#include <algorithm>

namespace tmog::ui {

namespace {

QLabel *label(const QString &text, const char *objectName, QWidget *parent)
{
    auto *item = new QLabel(text, parent);
    item->setObjectName(QString::fromLatin1(objectName));
    item->setWordWrap(true);
    return item;
}

int presentSamples(const QVector<TimedSample> &history)
{
    return static_cast<int>(history.size());
}

double averageOf(const QVector<TimedSample> &history)
{
    if (history.isEmpty()) {
        return 0.0;
    }
    double total = 0.0;
    for (const TimedSample &sample : history) {
        total += sample.value;
    }
    return total / static_cast<double>(history.size());
}

double peakOf(const QVector<TimedSample> &history)
{
    double peak = 0.0;
    for (const TimedSample &sample : history) {
        peak = std::max(peak, sample.value);
    }
    return peak;
}

QString formatForScale(double value, HistoryChart::Scale scale)
{
    switch (scale) {
    case HistoryChart::Scale::Percent:
        return formatPercent(value);
    case HistoryChart::Scale::Ratio:
        return formatRatio(value);
    case HistoryChart::Scale::Temperature:
        return formatTemp(value);
    case HistoryChart::Scale::Watts:
        return formatWatts(value);
    default:
        return formatRate(value);
    }
}

} // namespace

PerformancePage::PerformancePage(QWidget *parent)
    : QWidget(parent)
    , m_theme(themeById(QStringLiteral("dark")))
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll = scroll;
    scroll->viewport()->setObjectName(QStringLiteral("ScrollViewport"));
    scroll->viewport()->setAutoFillBackground(false);

    auto *content = new QWidget(scroll);
    auto *layout = new QHBoxLayout(content);
    layout->setContentsMargins(22, 0, 16, 18);
    layout->setSpacing(12);

    m_rail = new QFrame(content);
    m_rail->setObjectName(QStringLiteral("Card"));
    m_rail->setFixedWidth(400);
    buildRail(m_rail);
    layout->addWidget(m_rail, 0);

    m_detailCard = new QFrame(content);
    m_detailCard->setObjectName(QStringLiteral("Card"));
    buildDetail(m_detailCard);
    layout->addWidget(m_detailCard, 1);

    scroll->setWidget(content);
    outer->addWidget(scroll, 1);
    selectSubsystem(Subsystem::Cpu);
}

void PerformancePage::buildRail(QWidget *parent)
{
    auto *layout = new QVBoxLayout(parent);
    layout->setContentsMargins(16, 6, 16, 8);
    layout->setSpacing(0);
    layout->addWidget(label(QStringLiteral("Subsystems"), "CardTitle", parent));
    layout->addWidget(label(QStringLiteral("Choose a history to inspect."), "MetricDetail", parent));
    layout->addSpacing(6);

    const QString titles[8] = {
        QStringLiteral("CPU"),
        QStringLiteral("Memory"),
        QStringLiteral("Network"),
        QStringLiteral("Storage"),
        QStringLiteral("Process pressure"),
        QStringLiteral("Temperature"),
        QStringLiteral("Power"),
        QStringLiteral("GPU"),
    };
    const QString icons[8] = {
        QStringLiteral("summary"),
        QStringLiteral("app-history"),
        QStringLiteral("connections"),
        QStringLiteral("deep-space"),
        QStringLiteral("benchmarks"),
        QStringLiteral("drivers"),
        QStringLiteral("power-freq"),
        QStringLiteral("performance"),
    };
    const QColor accents[8] = {
        m_theme.cpu,
        m_theme.memory,
        m_theme.network,
        m_theme.disk,
        m_theme.thermal,
        m_theme.thermal,
        m_theme.energy,
        m_theme.gpu,
    };

    for (int index = 0; index < 8; ++index) {
        auto *row = new QFrame(parent);
        row->setObjectName(QStringLiteral("SubsystemRow"));
        row->setMinimumHeight(46);
        row->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
        row->setCursor(Qt::PointingHandCursor);
        row->setProperty("rowIndex", index);
        row->installEventFilter(this);

        auto *rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(12, 3, 12, 3);
        rowLayout->setSpacing(10);

        auto *icon = new LineIcon(icons[index], row);
        icon->setIconSize(20);
        icon->setColor(accents[index]);
        rowLayout->addWidget(icon, 0, Qt::AlignVCenter);

        auto *text = new QVBoxLayout();
        text->setSpacing(0);
        text->addWidget(label(titles[index], "SignalLabel", row));
        m_rows[index].detail = label(QStringLiteral("Waiting for samples"), "MetricDetail", row);
        m_rows[index].detail->setWordWrap(false);
        text->addWidget(m_rows[index].detail);
        rowLayout->addLayout(text, 1);

        m_rows[index].value = label(QStringLiteral("—"), "SignalValue", row);
        m_rows[index].value->setWordWrap(false);
        rowLayout->addWidget(m_rows[index].value, 0, Qt::AlignVCenter);

        m_rows[index].frame = row;
        m_rows[index].accent = accents[index];
        styleRow(static_cast<Subsystem>(index));
        layout->addWidget(row);
        if (index < 7) {
            layout->addSpacing(1);
        }
    }

    layout->addSpacing(10);

    auto *snapshot = new QFrame(parent);
    snapshot->setObjectName(QStringLiteral("SnapshotPanel"));
    auto *snapshotLayout = new QVBoxLayout(snapshot);
    snapshotLayout->setContentsMargins(12, 6, 12, 6);
    snapshotLayout->setSpacing(1);
    snapshotLayout->addWidget(label(QStringLiteral("Live snapshot"), "SignalLabel", snapshot));
    const auto addSnapshotRow = [&](const QString &name, QLabel *&value) {
        auto *row = new QHBoxLayout();
        row->setSpacing(8);
        row->addWidget(label(name, "MetricDetail", snapshot), 1);
        value = label(QStringLiteral("—"), "MetricValueCompact", snapshot);
        value->setWordWrap(false);
        row->addWidget(value, 0);
        snapshotLayout->addLayout(row);
    };
    addSnapshotRow(QStringLiteral("Processes"), m_railProcesses);
    addSnapshotRow(QStringLiteral("Logical CPUs"), m_railCpus);
    addSnapshotRow(QStringLiteral("Samples in view"), m_railSamples);
    layout->addWidget(snapshot);

    layout->addStretch(1);
}

void PerformancePage::buildDetail(QWidget *parent)
{
    auto *layout = new QVBoxLayout(parent);
    layout->setContentsMargins(22, 16, 22, 14);
    layout->setSpacing(3);

    auto *top = new QHBoxLayout();
    top->setSpacing(12);
    auto *titleBlock = new QVBoxLayout();
    titleBlock->setSpacing(2);
    m_title = label(QStringLiteral("CPU"), "DetailTitle", parent);
    titleBlock->addWidget(m_title);
    m_detail = label(QStringLiteral("System-wide utilization"), "MetricDetail", parent);
    titleBlock->addWidget(m_detail);
    top->addLayout(titleBlock, 1);
    m_state = label(QStringLiteral("WAITING"), "MetricState", parent);
    top->addWidget(m_state, 0, Qt::AlignTop);
    layout->addLayout(top);

    m_value = label(QStringLiteral("—"), "MetricValue", parent);
    m_value->setWordWrap(false);
    layout->addWidget(m_value);
    layout->addSpacing(4);

    m_chart = new HistoryChart(HistoryChart::Scale::Percent, parent);
    m_chart->setMinimumHeight(56);
    layout->addWidget(m_chart, 1);

    // Only the CPU subsystem shows per-logical-processor detail.
    m_coreSection = new QWidget(parent);
    auto *coreLayout = new QVBoxLayout(m_coreSection);
    coreLayout->setContentsMargins(0, 6, 0, 0);
    coreLayout->setSpacing(4);
    coreLayout->addWidget(label(QStringLiteral("Per-logical-processor"), "MetricDetail",
                               m_coreSection));
    m_coreGrid = new CoreGrid(m_coreSection);
    coreLayout->addWidget(m_coreGrid);
    m_coreSection->setVisible(false);
    layout->addWidget(m_coreSection, 0);

    auto *legend = new QHBoxLayout();
    legend->setSpacing(18);
    m_legendPrimary = label(QStringLiteral("● Receive"), "ChartLegend", parent);
    m_legendSecondary = label(QStringLiteral("● Transmit"), "ChartLegend", parent);
    legend->addWidget(m_legendPrimary);
    legend->addWidget(m_legendSecondary);
    legend->addStretch();
    layout->addLayout(legend);
    layout->addSpacing(8);

    auto *stats = new QHBoxLayout();
    stats->setSpacing(24);
    const QString statTitles[4] = {
        QStringLiteral("Current"),
        QStringLiteral("Average"),
        QStringLiteral("Peak"),
        QStringLiteral("Samples"),
    };
    QLabel **statValues[4] = {
        &m_statCurrent,
        &m_statAverage,
        &m_statPeak,
        &m_statSamples,
    };
    for (int index = 0; index < 4; ++index) {
        auto *column = new QVBoxLayout();
        column->setSpacing(2);
        column->addWidget(label(statTitles[index], "MetricDetail", parent));
        *statValues[index] = label(QStringLiteral("—"), "SignalValue", parent);
        (*statValues[index])->setWordWrap(false);
        column->addWidget(*statValues[index]);
        stats->addLayout(column, 1);
    }
    layout->addLayout(stats);

    m_source = label(QStringLiteral("Waiting for the first sample."), "MetricDetail", parent);
    m_source->setWordWrap(true);
    layout->addWidget(m_source);
}

void PerformancePage::styleRow(Subsystem subsystem)
{
    const int index = static_cast<int>(subsystem);
    Row &row = m_rows[index];
    if (!row.frame) {
        return;
    }
    const bool selected = subsystem == m_selected;
    QColor tint = row.accent;
    tint.setAlphaF(selected ? (m_theme.dark ? 0.15 : 0.11) : 0.0);
    QColor border = row.accent;
    border.setAlphaF(selected ? (m_theme.dark ? 0.42 : 0.34) : 0.0);
    row.frame->setStyleSheet(
        QStringLiteral("QFrame#SubsystemRow { background: rgba(%1,%2,%3,%4); "
                       "border: 1px solid rgba(%5,%6,%7,%8); "
                       "border-radius: 14px; } "
                       "QFrame#SubsystemRow:hover { background: rgba(%1,%2,%3,%10); }")
            .arg(tint.red())
            .arg(tint.green())
            .arg(tint.blue())
            .arg(tint.alphaF(), 0, 'f', 3)
            .arg(border.red())
            .arg(border.green())
            .arg(border.blue())
            .arg(border.alphaF(), 0, 'f', 3)
            .arg(selected ? row.accent.name() : m_theme.line.name())
            .arg(m_theme.dark ? 0.08 : 0.06, 0, 'f', 3));
    row.frame->style()->unpolish(row.frame);
    row.frame->style()->polish(row.frame);
}

void PerformancePage::selectSubsystem(Subsystem subsystem)
{
    m_selected = subsystem;
    for (int index = 0; index < 8; ++index) {
        styleRow(static_cast<Subsystem>(index));
    }
    refreshDetail();
}

bool PerformancePage::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::MouseButtonRelease) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() == Qt::LeftButton) {
            for (int index = 0; index < 8; ++index) {
                if (watched == m_rows[index].frame) {
                    selectSubsystem(static_cast<Subsystem>(index));
                    return true;
                }
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void PerformancePage::apply(const MetricsSnapshot &snapshot)
{
    m_snapshot = snapshot;
    m_hasSnapshot = true;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    appendTimedSample(m_cpuHistory, nowMs, snapshot.cpuPercent);
    appendTimedSample(m_memoryHistory, nowMs, snapshot.memoryPercent);
    appendTimedSample(m_downHistory, nowMs, snapshot.networkDownPerSecond);
    appendTimedSample(m_upHistory, nowMs, snapshot.networkUpPerSecond);
    appendTimedSample(m_storageHistory, nowMs, snapshot.storagePercent);
    appendTimedSample(m_pressureHistory, nowMs, snapshot.processPressure);
    appendTimedSample(m_tempHistory, nowMs, snapshot.thermal.cpuDieC);
    appendTimedSample(m_powerHistory, nowMs, snapshot.power.macWatts);
    appendTimedSample(m_gpuHistory, nowMs, snapshot.gpu.utilization);
    if (m_coreGrid) {
        m_coreGrid->setCores(snapshot.cores, m_theme);
    }
    refreshRows();
    refreshDetail();
}

void PerformancePage::setScrollEnabled(bool enabled)
{
    if (!m_scroll) {
        return;
    }
    const auto policy = enabled ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff;
    m_scroll->setVerticalScrollBarPolicy(policy);
    m_scroll->setHorizontalScrollBarPolicy(policy);
}

void PerformancePage::setTheme(const ThemeTokens &theme)
{
    m_theme = theme;
    const QColor accents[8] = {
        theme.cpu,
        theme.memory,
        theme.network,
        theme.disk,
        theme.thermal,
        theme.thermal,
        theme.energy,
        theme.gpu,
    };
    for (int index = 0; index < 8; ++index) {
        m_rows[index].accent = accents[index];
        styleRow(static_cast<Subsystem>(index));
    }
    if (m_coreGrid) {
        m_coreGrid->setTheme(theme);
    }
    if (m_hasSnapshot) {
        refreshRows();
        refreshDetail();
    }
}

void PerformancePage::refreshRows()
{
    const MetricsSnapshot &snapshot = m_snapshot;
    const auto setRow = [this](Subsystem subsystem,
                               const QString &value,
                               const QString &detail,
                               bool available) {
        Row &row = m_rows[static_cast<int>(subsystem)];
        row.value->setText(value);
        row.value->setToolTip(value);
        const int detailWidth = row.detail->width();
        row.detail->setText(detailWidth > 40
                                 ? row.detail->fontMetrics().elidedText(
                                       detail, Qt::ElideRight, detailWidth)
                                 : detail);
        row.detail->setToolTip(detail);
        row.value->setStyleSheet(
            QStringLiteral("color: %1;").arg(available ? row.accent.name()
                                                       : m_theme.textMuted.name()));
    };

    setRow(Subsystem::Cpu,
           snapshot.cpuPercent.hasValue() ? formatPercent(snapshot.cpuPercent.value)
                                          : QStringLiteral("—"),
           snapshot.cpuPercent.hasValue()
               ? QStringLiteral("%1 logical processors").arg(snapshot.logicalCpus)
               : snapshot.cpuPercent.detail,
           snapshot.cpuPercent.hasValue());
    setRow(Subsystem::Memory,
           snapshot.memoryPercent.hasValue() ? formatPercent(snapshot.memoryPercent.value)
                                             : QStringLiteral("—"),
           snapshot.memoryPercent.hasValue() ? snapshot.memoryPercent.detail
                                             : snapshot.memoryPercent.detail,
           snapshot.memoryPercent.hasValue());

    const Reading network =
        combineReadings(snapshot.networkDownPerSecond, snapshot.networkUpPerSecond);
    const auto compactRate = [](double value) {
        QString text = formatRate(value);
        text.replace(QStringLiteral(" KiB/s"), QStringLiteral("K"));
        text.replace(QStringLiteral(" MiB/s"), QStringLiteral("M"));
        text.replace(QStringLiteral(" GiB/s"), QStringLiteral("G"));
        text.replace(QStringLiteral(" B/s"), QStringLiteral("B"));
        return text;
    };
    setRow(Subsystem::Network,
           network.hasValue()
               ? QStringLiteral("↓%1 ↑%2")
                     .arg(compactRate(snapshot.networkDownPerSecond.value),
                          compactRate(snapshot.networkUpPerSecond.value))
               : QStringLiteral("—"),
           network.hasValue()
               ? QStringLiteral("Non-loopback traffic")
               : network.detail,
           network.hasValue());
    QString storageDetail = snapshot.storagePercent.detail;
    if (snapshot.diskReadPerSecond.hasValue() && snapshot.diskWritePerSecond.hasValue()) {
        storageDetail += QStringLiteral(" · ↓%1 ↑%2")
                             .arg(formatRate(snapshot.diskReadPerSecond.value),
                                  formatRate(snapshot.diskWritePerSecond.value));
    }
    setRow(Subsystem::Storage,
           snapshot.storagePercent.hasValue() ? formatPercent(snapshot.storagePercent.value)
                                              : QStringLiteral("—"),
           storageDetail,
           snapshot.storagePercent.hasValue());
    setRow(Subsystem::Pressure,
           snapshot.processPressure.hasValue() ? formatRatio(snapshot.processPressure.value)
                                               : QStringLiteral("—"),
           snapshot.processPressure.hasValue() ? snapshot.processPressure.detail
                                               : snapshot.processPressure.detail,
           snapshot.processPressure.hasValue());

    const QString tempValue = snapshot.thermal.cpuDieC.hasValue()
        ? formatTemp(snapshot.thermal.cpuDieC.value)
        : QStringLiteral("—");
    QString tempDetail = snapshot.thermal.cpuDieC.detail;
    if (snapshot.thermal.cpuDieC.hasValue()) {
        if (snapshot.thermal.gpuDieC.hasValue()) {
            tempDetail += QStringLiteral(" · GPU %1")
                              .arg(formatTemp(snapshot.thermal.gpuDieC.value));
        }
        if (!snapshot.thermal.pressureState.isEmpty()) {
            tempDetail += QStringLiteral(" · %1").arg(snapshot.thermal.pressureState);
        }
        if (snapshot.thermal.fansAvailable && !snapshot.thermal.fans.isEmpty()) {
            tempDetail += QStringLiteral(" · %1 fans").arg(snapshot.thermal.fans.size());
        }
    }
    setRow(Subsystem::Temperature, tempValue, tempDetail, snapshot.thermal.cpuDieC.hasValue());

    const QString powerValue = snapshot.power.macWatts.hasValue()
        ? formatWatts(snapshot.power.macWatts.value)
        : QStringLiteral("—");
    QString powerDetail = snapshot.power.macWatts.detail;
    if (snapshot.power.macWatts.hasValue()) {
        const auto watts = [](const Reading &reading) {
            return reading.hasValue() ? formatWatts(reading.value) : QStringLiteral("—");
        };
        powerDetail = QStringLiteral("CPU %1 · GPU %2 · ANE %3")
                          .arg(watts(snapshot.power.cpuWatts),
                               watts(snapshot.power.gpuWatts),
                               watts(snapshot.power.aneWatts));
    }
    setRow(Subsystem::Power, powerValue, powerDetail, snapshot.power.macWatts.hasValue());

    const QString gpuValue = snapshot.gpu.utilization.hasValue()
        ? formatPercent(snapshot.gpu.utilization.value)
        : QStringLiteral("—");
    QString gpuDetail = snapshot.gpu.utilization.detail;
    if (snapshot.gpu.utilization.hasValue()
        && (snapshot.gpu.awake.hasValue() || snapshot.gpu.clockMHz.hasValue())) {
        const auto percent = [](const Reading &reading) {
            return reading.hasValue() ? formatPercent(reading.value) : QStringLiteral("—");
        };
        gpuDetail = QStringLiteral("Awake %1 · clock %2")
                        .arg(percent(snapshot.gpu.awake),
                             snapshot.gpu.clockMHz.hasValue()
                                 ? formatMHz(snapshot.gpu.clockMHz.value)
                                 : QStringLiteral("—"));
    }
    setRow(Subsystem::Gpu, gpuValue, gpuDetail, snapshot.gpu.utilization.hasValue());

    if (m_railProcesses) {
        m_railProcesses->setText(snapshot.processCount > 0
                                     ? QString::number(snapshot.processCount)
                                     : QStringLiteral("—"));
    }
    if (m_railCpus) {
        m_railCpus->setText(snapshot.logicalCpus > 0
                                ? QString::number(snapshot.logicalCpus)
                                : QStringLiteral("—"));
    }
    if (m_railSamples) {
        m_railSamples->setText(QString::number(presentSamples(m_cpuHistory)));
    }
}

void PerformancePage::refreshDetail()
{
    if (!m_chart) {
        return;
    }

    m_chart->setGridColor(m_theme.line);
    const MetricsSnapshot &snapshot = m_snapshot;
    const Reading network =
        combineReadings(snapshot.networkDownPerSecond, snapshot.networkUpPerSecond);

    Reading reading;
    QColor accent = m_theme.cpu;
    HistoryChart::Scale scale = HistoryChart::Scale::Percent;
    const QVector<TimedSample> *primary = &m_cpuHistory;
    const QVector<TimedSample> *secondary = nullptr;
    QString title;
    QString value = QStringLiteral("—");
    QString detail;
    QString source;

    switch (m_selected) {
    case Subsystem::Cpu:
        reading = snapshot.cpuPercent;
        accent = m_theme.cpu;
        scale = HistoryChart::Scale::Percent;
        primary = &m_cpuHistory;
        title = QStringLiteral("CPU");
        value = reading.hasValue() ? formatPercent(reading.value) : QStringLiteral("—");
        detail = QStringLiteral("System-wide utilization");
        source = reading.hasValue()
            ? QStringLiteral("%1 logical processors")
                  .arg(snapshot.logicalCpus > 0 ? snapshot.logicalCpus : 0)
            : reading.detail;
        break;
    case Subsystem::Memory:
        reading = snapshot.memoryPercent;
        accent = m_theme.memory;
        scale = HistoryChart::Scale::Percent;
        primary = &m_memoryHistory;
        title = QStringLiteral("Memory");
        value = reading.hasValue() ? formatPercent(reading.value) : QStringLiteral("—");
        detail = QStringLiteral("Physical memory in use");
        source = memoryDetailLine(snapshot);
        break;
    case Subsystem::Network:
        reading = network;
        accent = m_theme.network;
        scale = HistoryChart::Scale::Rate;
        primary = &m_downHistory;
        secondary = &m_upHistory;
        title = QStringLiteral("Network");
        value = reading.hasValue()
            ? QStringLiteral("↓ %1   ↑ %2")
                  .arg(formatRate(snapshot.networkDownPerSecond.value),
                       formatRate(snapshot.networkUpPerSecond.value))
            : QStringLiteral("—");
        detail = QStringLiteral("Receive and transmit, non-loopback interfaces");
        source = reading.hasValue()
            ? QStringLiteral("Session total ↓ %1   ↑ %2")
                  .arg(formatBytes(snapshot.networkDownTotalBytes),
                       formatBytes(snapshot.networkUpTotalBytes))
            : reading.detail;
        break;
    case Subsystem::Storage:
        reading = snapshot.storagePercent;
        accent = m_theme.disk;
        scale = HistoryChart::Scale::Percent;
        primary = &m_storageHistory;
        title = QStringLiteral("Storage");
        value = reading.hasValue() ? formatPercent(reading.value) : QStringLiteral("—");
        detail = QStringLiteral("System volume capacity");
        source = reading.detail;
        break;
    case Subsystem::Pressure:
        reading = snapshot.processPressure;
        accent = m_theme.thermal;
        scale = HistoryChart::Scale::Ratio;
        primary = &m_pressureHistory;
        title = QStringLiteral("Process pressure");
        value = reading.hasValue() ? formatRatio(reading.value) : QStringLiteral("—");
        detail = QStringLiteral("Runnable or queued work per logical CPU");
        source = reading.detail;
        break;
    case Subsystem::Temperature: {
        reading = snapshot.thermal.cpuDieC;
        accent = m_theme.thermal;
        scale = HistoryChart::Scale::Temperature;
        primary = &m_tempHistory;
        title = QStringLiteral("Temperature");
        value = reading.hasValue() ? formatTemp(reading.value) : QStringLiteral("—");
        detail = QStringLiteral("Hottest CPU die sensor");
        const auto temp = [](const Reading &reading) {
            return reading.hasValue() ? formatTemp(reading.value) : QStringLiteral("—");
        };
        source = reading.hasValue()
            ? QStringLiteral("GPU %1 · SSD %2 · battery %3")
                  .arg(temp(snapshot.thermal.gpuDieC),
                       temp(snapshot.thermal.ssdC),
                       temp(snapshot.thermal.batteryC))
            : reading.detail;
        if (reading.hasValue() && !snapshot.thermal.pressureState.isEmpty()) {
            source += QStringLiteral(" · pressure %1").arg(snapshot.thermal.pressureState);
        }
        break;
    }
    case Subsystem::Power: {
        reading = snapshot.power.macWatts;
        accent = m_theme.energy;
        scale = HistoryChart::Scale::Watts;
        primary = &m_powerHistory;
        title = QStringLiteral("Power");
        value = reading.hasValue() ? formatWatts(reading.value) : QStringLiteral("—");
        detail = QStringLiteral("Whole-system draw");
        const auto watts = [](const Reading &reading) {
            return reading.hasValue() ? formatWatts(reading.value) : QStringLiteral("—");
        };
        source = reading.hasValue()
            ? QStringLiteral("CPU %1 · GPU %2 · ANE %3 · battery %4")
                  .arg(watts(snapshot.power.cpuWatts),
                       watts(snapshot.power.gpuWatts),
                       watts(snapshot.power.aneWatts),
                       watts(snapshot.power.batteryFlowW))
            : reading.detail;
        break;
    }
    case Subsystem::Gpu: {
        reading = snapshot.gpu.utilization;
        accent = m_theme.gpu;
        scale = HistoryChart::Scale::Percent;
        primary = &m_gpuHistory;
        title = QStringLiteral("GPU");
        value = reading.hasValue() ? formatPercent(reading.value) : QStringLiteral("—");
        detail = QStringLiteral("Busy share across all GPU cores");
        source = reading.hasValue()
            ? QStringLiteral("Awake %1 · clock %2 · limited %3")
                  .arg(snapshot.gpu.awake.hasValue() ? formatPercent(snapshot.gpu.awake.value)
                                                     : QStringLiteral("—"),
                       snapshot.gpu.clockMHz.hasValue() ? formatMHz(snapshot.gpu.clockMHz.value)
                                                        : QStringLiteral("—"),
                       snapshot.gpu.limitedShare.hasValue()
                           ? formatPercent(snapshot.gpu.limitedShare.value)
                           : QStringLiteral("—"))
            : reading.detail;
        break;
    }
    }

    m_title->setText(title);
    m_detail->setText(detail);
    m_value->setText(value);
    m_value->setStyleSheet(
        QStringLiteral("color: %1;").arg(reading.hasValue() ? accent.name()
                                                             : m_theme.textMuted.name()));
    m_source->setText(source);
    applyReadingState(m_state, reading, m_theme, accent);

    if (m_coreSection) {
        m_coreSection->setVisible(m_selected == Subsystem::Cpu
                                  && m_coreGrid != nullptr && m_coreGrid->coreCount() > 0);
    }

    m_chart->setScale(scale);
    m_chart->setPrimary(*primary, accent);
    if (secondary) {
        m_chart->setSecondary(*secondary, m_theme.memory);
    } else {
        m_chart->setSecondary(QVector<TimedSample>(), m_theme.memory);
    }

    const int samples = presentSamples(*primary);
    m_statCurrent->setText(value);
    m_statCurrent->setStyleSheet(
        QStringLiteral("color: %1;").arg(reading.hasValue() ? accent.name()
                                                             : m_theme.textMuted.name()));
    if (m_selected == Subsystem::Network) {
        m_statAverage->setText(QStringLiteral("↓ %1").arg(formatRate(averageOf(m_downHistory))));
        m_statPeak->setText(QStringLiteral("↓ %1").arg(formatRate(peakOf(m_downHistory))));
    } else {
        m_statAverage->setText(formatForScale(averageOf(*primary), scale));
        m_statPeak->setText(formatForScale(peakOf(*primary), scale));
    }
    m_statSamples->setText(QString::number(samples));

    if (m_legendPrimary && m_legendSecondary) {
        const bool showLegend = m_selected == Subsystem::Network;
        m_legendPrimary->setVisible(showLegend);
        m_legendSecondary->setVisible(showLegend);
        m_legendPrimary->setStyleSheet(
            QStringLiteral("color: %1;").arg(m_theme.network.name()));
        m_legendSecondary->setStyleSheet(
            QStringLiteral("color: %1;").arg(m_theme.memory.name()));
    }
}

} // namespace tmog::ui
