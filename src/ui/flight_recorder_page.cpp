#include "ui/flight_recorder_page.h"

#include "core/version.h"

#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

namespace tmog::ui {

namespace {

constexpr int kMaxSamples = 3600;
constexpr qint64 kRecordCadenceMs = 1000;

QString percentText(const Reading &reading)
{
    if (!reading.hasValue()) {
        return reading.detail.isEmpty() ? QStringLiteral("—") : QStringLiteral("— (%1)").arg(reading.detail);
    }
    return QStringLiteral("%1%").arg(reading.value, 0, 'f', 1);
}

QString defaultTraceBase()
{
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString stamp =
        QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    return QDir(folder).filePath(QStringLiteral("tmog-trace-%1").arg(stamp));
}

QString defaultTracePath()
{
    return defaultTraceBase() + QStringLiteral(".tmx");
}

} // namespace

FlightRecorderPage::FlightRecorderPage(QWidget *parent)
    : QWidget(parent)
    , m_theme(themeById(QStringLiteral("dark")))
{
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(22, 0, 16, 18);
    outer->setSpacing(12);

    auto *toolbar = new QHBoxLayout();
    toolbar->setSpacing(10);
    m_recordButton = new QPushButton(QStringLiteral("Record"), this);
    m_recordButton->setObjectName(QStringLiteral("PrimaryButton"));
    toolbar->addWidget(m_recordButton);
    m_playButton = new QPushButton(QStringLiteral("Play"), this);
    m_playButton->setObjectName(QStringLiteral("ToolbarButton"));
    m_playButton->setEnabled(false);
    toolbar->addWidget(m_playButton);
    m_openButton = new QPushButton(QStringLiteral("Open…"), this);
    m_openButton->setObjectName(QStringLiteral("ToolbarButton"));
    toolbar->addWidget(m_openButton);
    m_saveButton = new QPushButton(QStringLiteral("Save…"), this);
    m_saveButton->setObjectName(QStringLiteral("ToolbarButton"));
    m_saveButton->setEnabled(false);
    toolbar->addWidget(m_saveButton);
    m_exportButton = new QPushButton(QStringLiteral("Export…"), this);
    m_exportButton->setObjectName(QStringLiteral("ToolbarButton"));
    m_exportButton->setEnabled(false);
    toolbar->addWidget(m_exportButton);
    toolbar->addStretch(1);
    m_status = new QLabel(QStringLiteral("Idle · nothing recorded"), this);
    m_status->setObjectName(QStringLiteral("SignalLabel"));
    toolbar->addWidget(m_status);
    outer->addLayout(toolbar);

    auto *chartCard = new QFrame(this);
    chartCard->setObjectName(QStringLiteral("Card"));
    auto *chartLayout = new QVBoxLayout(chartCard);
    chartLayout->setContentsMargins(18, 12, 18, 12);
    chartLayout->setSpacing(6);
    auto *chartTitle = new QLabel(QStringLiteral("CPU and memory across the trace"), chartCard);
    chartTitle->setObjectName(QStringLiteral("SignalLabel"));
    chartLayout->addWidget(chartTitle);
    m_chart = new HistoryChart(HistoryChart::Scale::Percent, chartCard);
    m_chart->setMinimumHeight(170);
    m_chart->setPrimary({}, m_theme.cpu);
    m_chart->setSecondary({}, m_theme.memory);
    m_chart->setGridColor(m_theme.line);
    chartLayout->addWidget(m_chart, 1);
    outer->addWidget(chartCard);

    auto *timeline = new QHBoxLayout();
    timeline->setSpacing(12);
    m_slider = new QSlider(Qt::Horizontal, this);
    m_slider->setRange(0, 0);
    m_slider->setEnabled(false);
    timeline->addWidget(m_slider, 1);
    m_position = new QLabel(QStringLiteral("—"), this);
    m_position->setObjectName(QStringLiteral("MetricDetail"));
    timeline->addWidget(m_position);
    outer->addLayout(timeline);

    auto *detail = new QFrame(this);
    detail->setObjectName(QStringLiteral("Card"));
    auto *detailLayout = new QVBoxLayout(detail);
    detailLayout->setContentsMargins(18, 12, 18, 12);
    detailLayout->setSpacing(4);
    m_summary = new QLabel(QStringLiteral("Record a slowdown to keep the evidence, or open a "
                                         "saved trace."),
                           detail);
    m_summary->setObjectName(QStringLiteral("CardTitle"));
    detailLayout->addWidget(m_summary);
    m_values = new QLabel(QStringLiteral("—"), detail);
    m_values->setWordWrap(true);
    m_values->setTextInteractionFlags(Qt::TextSelectableByMouse);
    detailLayout->addWidget(m_values);
    outer->addWidget(detail);

    m_processes = new QTreeWidget(this);
    m_processes->setObjectName(QStringLiteral("ProcessTree"));
    m_processes->setColumnCount(4);
    m_processes->setHeaderLabels({QStringLiteral("Process"),
                                  QStringLiteral("PID"),
                                  QStringLiteral("CPU"),
                                  QStringLiteral("Memory")});
    m_processes->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_processes->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_processes->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_processes->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_processes->setSelectionMode(QAbstractItemView::SingleSelection);
    m_processes->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_processes->setRootIsDecorated(false);
    outer->addWidget(m_processes, 1);

    m_playTimer = new QTimer(this);
    m_playTimer->setInterval(200);
    connect(m_playTimer, &QTimer::timeout, this, [this]() {
        if (m_selected + 1 >= m_trace.samples.size()) {
            m_playTimer->stop();
            m_playButton->setText(QStringLiteral("Play"));
            return;
        }
        m_slider->setValue(m_selected + 1);
    });

    connect(m_recordButton, &QPushButton::clicked, this, &FlightRecorderPage::toggleRecording);
    connect(m_saveButton, &QPushButton::clicked, this, &FlightRecorderPage::saveTrace);
    connect(m_exportButton, &QPushButton::clicked, this, &FlightRecorderPage::exportTrace);
    connect(m_openButton, &QPushButton::clicked, this, &FlightRecorderPage::openTrace);
    connect(m_playButton, &QPushButton::clicked, this, &FlightRecorderPage::togglePlayback);
    connect(m_slider, &QSlider::valueChanged, this, &FlightRecorderPage::scrubTo);

    updateButtons();
}

void FlightRecorderPage::setTheme(const ThemeTokens &theme)
{
    m_theme = theme;
    m_chart->setGridColor(theme.line);
    // Rebuilds both series with the new colours; an empty trace stays empty.
    refreshTimeline();
}

void FlightRecorderPage::apply(const MetricsSnapshot &snapshot)
{
    if (!m_recording) {
        return;
    }
    const qint64 elapsed = m_elapsed.elapsed();
    if (m_lastAppendMs >= 0 && elapsed - m_lastAppendMs < kRecordCadenceMs) {
        return;
    }
    m_lastAppendMs = elapsed;
    if (!traceAppend(m_trace, snapshot, elapsed, kMaxSamples)) {
        m_recording = false;
        setStatus(QStringLiteral("Recording stopped at the %1 sample limit").arg(kMaxSamples));
        refreshTimeline();
        updateButtons();
        return;
    }
    m_hasTrace = true;
    if (m_trace.samples.size() % 5 == 0 || m_trace.samples.size() == 1) {
        refreshTimeline();
    } else {
        setStatus(QStringLiteral("Recording · %1 samples").arg(m_trace.samples.size()));
    }
}

void FlightRecorderPage::toggleRecording()
{
    if (m_recording) {
        m_recording = false;
        setStatus(QStringLiteral("Stopped · %1 samples").arg(m_trace.samples.size()));
        refreshTimeline();
        updateButtons();
        return;
    }
    if (m_playTimer->isActive()) {
        m_playTimer->stop();
    }
    m_trace = traceStart(QStringLiteral(TMOG_PRODUCT_NAME),
                         QSysInfo::prettyProductName(),
                         static_cast<int>(kRecordCadenceMs));
    m_elapsed.start();
    m_lastAppendMs = -1;
    m_recording = true;
    m_hasTrace = true;
    m_selected = 0;
    m_chart->setPrimary({}, m_theme.cpu);
    m_chart->setSecondary({}, m_theme.memory);
    m_processes->clear();
    setStatus(QStringLiteral("Recording · waiting for the first sample"));
    updateButtons();
}

void FlightRecorderPage::refreshTimeline()
{
    const int count = m_trace.samples.size();
    m_slider->setRange(0, qMax(0, count - 1));
    m_slider->setEnabled(count > 1);
    m_saveButton->setEnabled(m_hasTrace && count > 0);
    m_exportButton->setEnabled(m_hasTrace && count > 0 && !m_recording);
    m_playButton->setEnabled(count > 1);

    QVector<TimedSample> cpu;
    QVector<TimedSample> memory;
    if (count > 0) {
        const qint64 span = traceDurationMs(m_trace);
        m_chart->setWindowMs(qMax<qint64>(span + 1000, 2000));
        cpu.reserve(count);
        memory.reserve(count);
        for (const TraceSample &sample : m_trace.samples) {
            if (sample.cpu.hasValue()) {
                cpu.append(TimedSample{sample.offsetMs, sample.cpu.value});
            }
            if (sample.memory.hasValue()) {
                memory.append(TimedSample{sample.offsetMs, sample.memory.value});
            }
        }
    }
    m_chart->setPrimary(cpu, m_theme.cpu);
    m_chart->setSecondary(memory, m_theme.memory);
    m_summary->setText(m_hasTrace && count > 0 ? traceSummary(m_trace)
                                              : QStringLiteral("Record a slowdown to keep the "
                                                               "evidence, or open a saved trace."));

    if (count == 0) {
        m_position->setText(QStringLiteral("—"));
        m_values->setText(QStringLiteral("—"));
        m_processes->clear();
        return;
    }
    const int index = qBound(0, m_selected, count - 1);
    if (m_slider->value() != index) {
        const QSignalBlocker blocker(m_slider);
        m_slider->setValue(index);
    }
    showSample(index);
    if (m_recording) {
        setStatus(QStringLiteral("Recording · %1 samples").arg(count));
    }
}

void FlightRecorderPage::scrubTo(int index)
{
    if (m_trace.samples.isEmpty()) {
        return;
    }
    m_selected = qBound(0, index, m_trace.samples.size() - 1);
    showSample(m_selected);
}

void FlightRecorderPage::showSample(int index)
{
    if (index < 0 || index >= m_trace.samples.size()) {
        return;
    }
    const TraceSample &sample = m_trace.samples.at(index);
    m_position->setText(QStringLiteral("Sample %1 of %2 · +%3 s")
                            .arg(index + 1)
                            .arg(m_trace.samples.size())
                            .arg(sample.offsetMs / 1000.0, 0, 'f', 1));
    QString values = QStringLiteral("CPU %1 · Memory %2 · Pressure %3 · %4 processes")
                         .arg(percentText(sample.cpu),
                              percentText(sample.memory),
                              sample.pressure.hasValue()
                                  ? QStringLiteral("%1").arg(sample.pressure.value, 0, 'f', 2)
                                  : QStringLiteral("—"))
                         .arg(sample.processCount);
    if (sample.memoryUsedBytes > 0) {
        values += QStringLiteral(" · %1 in use").arg(formatBytes(sample.memoryUsedBytes));
    }
    if (!sample.headline.isEmpty()) {
        values += QStringLiteral(" · busiest: %1").arg(sample.headline);
    }
    m_values->setText(values);

    m_processes->clear();
    for (const TraceProcess &process : sample.topProcesses) {
        auto *item = new QTreeWidgetItem();
        item->setText(0, process.name);
        item->setText(1, QString::number(process.pid));
        item->setText(2, QStringLiteral("%1%").arg(process.cpuPercent, 0, 'f', 1));
        item->setText(3, formatBytes(process.rssBytes));
        item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(2, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(3, Qt::AlignRight | Qt::AlignVCenter);
        m_processes->addTopLevelItem(item);
    }
}

void FlightRecorderPage::saveTrace()
{
    if (m_trace.samples.isEmpty()) {
        return;
    }
    QString path = QFileDialog::getSaveFileName(this,
                                                QStringLiteral("Save trace"),
                                                defaultTracePath(),
                                                QStringLiteral("Task Manager OG trace (*.tmx);;"
                                                               "JSON (*.json)"));
    if (path.isEmpty()) {
        return;
    }
    if (QFileInfo(path).suffix().isEmpty()) {
        path += QStringLiteral(".tmx");
    }
    QString error;
    if (traceSave(path, m_trace, &error)) {
        setStatus(QStringLiteral("Saved %1 samples").arg(m_trace.samples.size()));
    } else {
        setStatus(error);
    }
}

void FlightRecorderPage::exportTrace()
{
    if (m_trace.samples.isEmpty()) {
        return;
    }
    QString selected;
    QString path = QFileDialog::getSaveFileName(this,
                                                QStringLiteral("Export trace"),
                                                defaultTraceBase(),
                                                QStringLiteral("CSV (*.csv);;Markdown (*.md)"),
                                                &selected);
    if (path.isEmpty()) {
        return;
    }
    const QString suffix = QFileInfo(path).suffix().toLower();
    bool markdown = false;
    if (suffix == QStringLiteral("md") || suffix == QStringLiteral("markdown")) {
        markdown = true;
    } else if (suffix != QStringLiteral("csv")) {
        if (suffix.isEmpty()) {
            path += selected.contains(QStringLiteral("Markdown")) ? QStringLiteral(".md")
                                                                  : QStringLiteral(".csv");
        }
        markdown = selected.contains(QStringLiteral("Markdown"));
    }
    QString error;
    const bool ok = markdown ? traceExportMarkdown(path, m_trace, &error)
                             : traceExportCsv(path, m_trace, &error);
    if (ok) {
        setStatus(QStringLiteral("Exported %1 samples to %2")
                      .arg(m_trace.samples.size())
                      .arg(QFileInfo(path).fileName()));
    } else {
        setStatus(error);
    }
}

void FlightRecorderPage::openTrace()
{
    const QString path = QFileDialog::getOpenFileName(
        this,
        QStringLiteral("Open trace"),
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
        QStringLiteral("Task Manager OG trace (*.tmx *.json);;All files (*)"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    const std::optional<FlightTrace> trace = traceLoad(path, &error);
    if (!trace) {
        setStatus(error);
        return;
    }
    m_trace = *trace;
    m_recording = false;
    m_hasTrace = true;
    m_selected = 0;
    if (m_playTimer->isActive()) {
        m_playTimer->stop();
        m_playButton->setText(QStringLiteral("Play"));
    }
    refreshTimeline();
    updateButtons();
    setStatus(QStringLiteral("Opened %1").arg(QFileInfo(path).fileName()));
}

void FlightRecorderPage::togglePlayback()
{
    if (m_trace.samples.size() < 2) {
        return;
    }
    if (m_playTimer->isActive()) {
        m_playTimer->stop();
        m_playButton->setText(QStringLiteral("Play"));
        return;
    }
    if (m_selected + 1 >= m_trace.samples.size()) {
        m_slider->setValue(0);
    }
    m_playButton->setText(QStringLiteral("Pause"));
    m_playTimer->start();
}

void FlightRecorderPage::setStatus(const QString &text)
{
    m_status->setText(text);
}

void FlightRecorderPage::updateButtons()
{
    m_recordButton->setText(m_recording ? QStringLiteral("Stop")
                                       : (m_hasTrace ? QStringLiteral("Record again")
                                                     : QStringLiteral("Record")));
    m_openButton->setEnabled(!m_recording);
    m_saveButton->setEnabled(!m_recording && !m_trace.samples.isEmpty());
    m_exportButton->setEnabled(!m_recording && !m_trace.samples.isEmpty());
}

} // namespace tmog::ui
