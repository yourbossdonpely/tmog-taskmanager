#include "ui/power_page.h"

#include "ui/reading_style.h"

#include <QDateTime>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollArea>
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

QFrame *card(QWidget *parent, QVBoxLayout **layoutOut)
{
    auto *frame = new QFrame(parent);
    frame->setObjectName(QStringLiteral("Card"));
    auto *layout = new QVBoxLayout(frame);
    layout->setContentsMargins(18, 14, 18, 12);
    layout->setSpacing(6);
    if (layoutOut) {
        *layoutOut = layout;
    }
    return frame;
}

} // namespace

namespace {

QString signedWatts(double watts)
{
    return QStringLiteral("%1%2 W")
        .arg(watts < 0.0 ? QStringLiteral("-") : QStringLiteral("+"))
        .arg(qAbs(watts), 0, 'f', 1);
}

} // namespace

PowerPage::PowerPage(QWidget *parent)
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
    outer->addWidget(scroll);

    auto *content = new QWidget(scroll);
    scroll->setWidget(content);
    auto *layout = new QVBoxLayout(content);
    layout->setContentsMargins(22, 0, 16, 18);
    layout->setSpacing(12);

    QVBoxLayout *powerLayout = nullptr;
    auto *powerCard = card(content, &powerLayout);
    auto *powerTop = new QHBoxLayout();
    powerTop->setSpacing(10);
    auto *powerTitles = new QVBoxLayout();
    powerTitles->setSpacing(2);
    powerTitles->addWidget(label(QStringLiteral("System power"), "CardTitle", powerCard));
    powerTitles->addWidget(label(QStringLiteral("Whole-system draw"), "MetricDetail", powerCard));
    powerTop->addLayout(powerTitles, 1);
    m_powerState = label(QStringLiteral("WAITING"), "MetricState", powerCard);
    powerTop->addWidget(m_powerState, 0, Qt::AlignTop);
    powerLayout->addLayout(powerTop);

    m_powerValue = label(QStringLiteral("—"), "MetricValue", powerCard);
    m_powerValue->setWordWrap(false);
    powerLayout->addWidget(m_powerValue);

    m_powerDetail = label(QStringLiteral("Waiting for power data"), "MetricDetail", powerCard);
    powerLayout->addWidget(m_powerDetail);

    m_powerChart = new HistoryChart(HistoryChart::Scale::Watts, powerCard);
    m_powerChart->setMinimumHeight(170);
    powerLayout->addWidget(m_powerChart);

    auto *domains = new QFormLayout();
    domains->setHorizontalSpacing(12);
    domains->setVerticalSpacing(4);
    m_domainCpu = new QLabel(powerCard);
    domains->addRow(QStringLiteral("CPU"), m_domainCpu);
    m_domainGpu = new QLabel(powerCard);
    domains->addRow(QStringLiteral("GPU"), m_domainGpu);
    m_domainAne = new QLabel(powerCard);
    domains->addRow(QStringLiteral("Neural engine"), m_domainAne);
    m_domainFlow = new QLabel(powerCard);
    domains->addRow(QStringLiteral("Battery flow"), m_domainFlow);
    powerLayout->addLayout(domains);
    layout->addWidget(powerCard);

    QVBoxLayout *freqLayout = nullptr;
    auto *freqCard = card(content, &freqLayout);
    auto *freqTop = new QHBoxLayout();
    freqTop->setSpacing(10);
    auto *freqTitles = new QVBoxLayout();
    freqTitles->setSpacing(2);
    freqTitles->addWidget(label(QStringLiteral("Frequency"), "CardTitle", freqCard));
    freqTitles->addWidget(label(QStringLiteral("Average across sampled cores"), "MetricDetail", freqCard));
    freqTop->addLayout(freqTitles, 1);
    m_freqState = label(QStringLiteral("WAITING"), "MetricState", freqCard);
    freqTop->addWidget(m_freqState, 0, Qt::AlignTop);
    freqLayout->addLayout(freqTop);

    m_freqValue = label(QStringLiteral("—"), "MetricValue", freqCard);
    m_freqValue->setWordWrap(false);
    freqLayout->addWidget(m_freqValue);

    m_freqDetail = label(QStringLiteral("Waiting for frequency data"), "MetricDetail", freqCard);
    freqLayout->addWidget(m_freqDetail);

    m_freqChart = new HistoryChart(HistoryChart::Scale::Frequency, freqCard);
    m_freqChart->setMinimumHeight(150);
    freqLayout->addWidget(m_freqChart);

    m_freqRows = label(QStringLiteral("—"), "MetricDetail", freqCard);
    freqLayout->addWidget(m_freqRows);
    layout->addWidget(freqCard);

    QVBoxLayout *batteryLayout = nullptr;
    auto *batteryCard = card(content, &batteryLayout);
    auto *batteryTop = new QHBoxLayout();
    batteryTop->setSpacing(10);
    auto *batteryTitles = new QVBoxLayout();
    batteryTitles->setSpacing(2);
    batteryTitles->addWidget(label(QStringLiteral("Battery"), "CardTitle", batteryCard));
    batteryTitles->addWidget(label(QStringLiteral("Charge and flow"), "MetricDetail", batteryCard));
    batteryTop->addLayout(batteryTitles, 1);
    m_batteryState = label(QStringLiteral("WAITING"), "MetricState", batteryCard);
    batteryTop->addWidget(m_batteryState, 0, Qt::AlignTop);
    batteryLayout->addLayout(batteryTop);

    m_batteryValue = label(QStringLiteral("—"), "MetricValue", batteryCard);
    m_batteryValue->setWordWrap(false);
    batteryLayout->addWidget(m_batteryValue);

    m_batteryRows = label(QStringLiteral("—"), "MetricDetail", batteryCard);
    batteryLayout->addWidget(m_batteryRows);
    layout->addWidget(batteryCard);
    layout->addStretch(1);
}

void PowerPage::apply(const MetricsSnapshot &snapshot)
{
    m_snapshot = snapshot;
    m_hasSnapshot = true;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    appendTimedSample(m_powerHistory, nowMs, snapshot.power.macWatts);
    appendTimedSample(m_freqHistory, nowMs, snapshot.frequency.averageMHz);
    refresh();
}

void PowerPage::setTheme(const ThemeTokens &theme)
{
    m_theme = theme;
    if (m_hasSnapshot) {
        refresh();
    } else {
        m_powerChart->setGridColor(theme.line);
        m_freqChart->setGridColor(theme.line);
    }
}

void PowerPage::refresh()
{
    const MetricsSnapshot &snapshot = m_snapshot;
    applyReadingState(m_powerState, snapshot.power.macWatts, m_theme, m_theme.energy);
    m_powerValue->setText(
        snapshot.power.macWatts.hasValue() ? formatWatts(snapshot.power.macWatts.value)
                                           : QStringLiteral("—"));
    m_powerValue->setStyleSheet(QStringLiteral("color: %1;")
                                    .arg((snapshot.power.macWatts.hasValue() ? m_theme.energy
                                                                            : m_theme.textMuted)
                                             .name()));
    m_powerDetail->setText(snapshot.power.macWatts.detail);
    m_powerChart->setGridColor(m_theme.line);
    m_powerChart->setPrimary(m_powerHistory, m_theme.energy);
    const auto watts = [](const Reading &reading) {
        return reading.hasValue() ? formatWatts(reading.value) : QStringLiteral("—");
    };
    m_domainCpu->setText(watts(snapshot.power.cpuWatts));
    m_domainGpu->setText(watts(snapshot.power.gpuWatts));
    m_domainAne->setText(watts(snapshot.power.aneWatts));
    m_domainFlow->setText(snapshot.power.batteryFlowW.hasValue()
                             ? signedWatts(snapshot.power.batteryFlowW.value)
                             : QStringLiteral("—"));

    applyReadingState(m_freqState, snapshot.frequency.averageMHz, m_theme, m_theme.cpu);
    m_freqValue->setText(
        snapshot.frequency.averageMHz.hasValue() ? formatMHz(snapshot.frequency.averageMHz.value)
                                                 : QStringLiteral("—"));
    m_freqValue->setStyleSheet(QStringLiteral("color: %1;")
                                   .arg((snapshot.frequency.averageMHz.hasValue() ? m_theme.cpu
                                                                                 : m_theme.textMuted)
                                            .name()));
    m_freqDetail->setText(snapshot.frequency.averageMHz.detail);
    m_freqChart->setGridColor(m_theme.line);
    m_freqChart->setPrimary(m_freqHistory, m_theme.cpu);
    m_freqRows->setText(snapshot.frequency.maxMHz.hasValue()
                            ? QStringLiteral("Fastest %1 · %2 cores")
                                  .arg(formatMHz(snapshot.frequency.maxMHz.value))
                                  .arg(snapshot.frequency.coresSampled)
                            : snapshot.frequency.maxMHz.detail);

    applyReadingState(m_batteryState, snapshot.power.batteryPercent, m_theme, m_theme.energy);
    m_batteryValue->setText(
        snapshot.power.batteryPercent.hasValue() ? formatPercent(snapshot.power.batteryPercent.value)
                                                 : QStringLiteral("—"));
    m_batteryValue->setStyleSheet(QStringLiteral("color: %1;")
                                      .arg((snapshot.power.batteryPercent.hasValue() ? m_theme.energy
                                                                                     : m_theme.textMuted)
                                               .name()));
    QString batteryLine = snapshot.power.batteryState;
    if (snapshot.power.batteryFlowW.hasValue()) {
        const QString flowText = signedWatts(snapshot.power.batteryFlowW.value);
        batteryLine = batteryLine.isEmpty()
            ? flowText
            : batteryLine + QStringLiteral(" · ") + flowText;
    }
    if (batteryLine.isEmpty()) {
        batteryLine = snapshot.power.batteryPercent.detail;
    }
    m_batteryRows->setText(batteryLine);
}

} // namespace tmog::ui
