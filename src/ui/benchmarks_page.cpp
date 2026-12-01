#include "ui/benchmarks_page.h"

#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QThread>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>

Q_DECLARE_METATYPE(tmog::BenchmarkResult)

namespace tmog::ui {

BenchmarkWorker::BenchmarkWorker(QObject *parent)
    : QObject(parent)
{
}

void BenchmarkWorker::requestCancel()
{
    m_cancel.store(true);
}

void BenchmarkWorker::run()
{
    m_cancel.store(false);
    runBenchmarkSuite(defaultBenchmarkParams(), m_cancel,
                      [this](const BenchmarkResult &result) { emit testReady(result); });
    emit runFinished(m_cancel.load());
}

namespace {

QString displayTime(const QString &iso)
{
    const QDateTime parsed =
        QDateTime::fromString(iso, Qt::ISODateWithMs);
    if (parsed.isValid()) {
        return parsed.toLocalTime().toString(QStringLiteral("yyyy-MM-dd hh:mm"));
    }
    return iso.isEmpty() ? QStringLiteral("Unknown time") : iso;
}

QString scoreText(const BenchmarkResult &result)
{
    if (!result.completed) {
        return QStringLiteral("—");
    }
    return formatBenchmarkScore(result.value, result.unit);
}

QString runScore(const BenchmarkRun &run, const QString &id)
{
    for (const BenchmarkResult &result : run.results) {
        if (result.id == id) {
            return scoreText(result);
        }
    }
    return QStringLiteral("—");
}

QLabel *sectionLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("SignalLabel"));
    return label;
}

} // namespace

BenchmarksPage::BenchmarksPage(QWidget *parent)
    : QWidget(parent)
    , m_theme(themeById(QStringLiteral("dark")))
{
    qRegisterMetaType<BenchmarkResult>();

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(22, 0, 16, 18);
    outer->setSpacing(12);

    auto *toolbar = new QHBoxLayout();
    toolbar->setSpacing(12);
    m_runButton = new QPushButton(QStringLiteral("Run Suite"), this);
    m_runButton->setObjectName(QStringLiteral("GhostButton"));
    toolbar->addWidget(m_runButton);
    m_cancelButton = new QPushButton(QStringLiteral("Cancel"), this);
    m_cancelButton->setObjectName(QStringLiteral("GhostButton"));
    m_cancelButton->setEnabled(false);
    toolbar->addWidget(m_cancelButton);
    m_progress = new QProgressBar(this);
    m_progress->setRange(0, 1);
    m_progress->setValue(0);
    m_progress->setTextVisible(false);
    toolbar->addWidget(m_progress, 1);
    m_status = new QLabel(QStringLiteral("No results yet"), this);
    m_status->setObjectName(QStringLiteral("MetricDetail"));
    toolbar->addWidget(m_status);
    outer->addLayout(toolbar);

    outer->addWidget(sectionLabel(QStringLiteral("Results"), this));
    m_results = new QTreeWidget(this);
    m_results->setObjectName(QStringLiteral("ProcessTree"));
    m_results->setColumnCount(3);
    m_results->setHeaderLabels({QStringLiteral("Test"),
                                QStringLiteral("Score"),
                                QStringLiteral("Detail")});
    m_results->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_results->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_results->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_results->setSortingEnabled(false);
    m_results->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_results->setSelectionMode(QAbstractItemView::SingleSelection);
    m_results->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_results->setRootIsDecorated(false);
    outer->addWidget(m_results, 1);

    outer->addWidget(sectionLabel(QStringLiteral("Previous runs"), this));
    m_history = new QTreeWidget(this);
    m_history->setObjectName(QStringLiteral("ProcessTree"));
    m_history->setColumnCount(7);
    m_history->setHeaderLabels({QStringLiteral("Run"),
                                QStringLiteral("CPU-ST"),
                                QStringLiteral("CPU-MT"),
                                QStringLiteral("Memory"),
                                QStringLiteral("Disk"),
                                QStringLiteral("Raster"),
                                QStringLiteral("GPU")});
    m_history->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int column = 1; column < 7; ++column) {
        m_history->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    }
    m_history->setSortingEnabled(false);
    m_history->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_history->setSelectionMode(QAbstractItemView::SingleSelection);
    m_history->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_history->setRootIsDecorated(false);
    outer->addWidget(m_history, 1);

    auto *method = new QFrame(this);
    method->setObjectName(QStringLiteral("Card"));
    auto *methodLayout = new QVBoxLayout(method);
    methodLayout->setContentsMargins(18, 12, 18, 12);
    methodLayout->setSpacing(4);
    methodLayout->addWidget(sectionLabel(QStringLiteral("Methodology"), method));
    auto *methodText = new QLabel(benchmarkMethodology(), method);
    methodText->setWordWrap(true);
    methodText->setTextInteractionFlags(Qt::TextSelectableByMouse);
    methodLayout->addWidget(methodText);
    outer->addWidget(method);

    connect(m_runButton, &QPushButton::clicked, this, &BenchmarksPage::startRun);
    connect(m_cancelButton, &QPushButton::clicked, this, &BenchmarksPage::cancelRun);

    m_historyRuns = loadBenchmarkHistory(defaultBenchmarkHistoryPath());
    if (!m_historyRuns.isEmpty()) {
        m_current = m_historyRuns.first().results;
        m_status->setText(QStringLiteral("Last run %1")
                              .arg(displayTime(m_historyRuns.first().startedIso)));
    } else {
        m_status->setText(QStringLiteral("No results yet — run the suite"));
    }
    refreshResults();
    refreshHistory();
}

BenchmarksPage::~BenchmarksPage()
{
    if (m_worker) {
        m_worker->requestCancel();
    }
    if (m_thread) {
        m_thread->quit();
        m_thread->wait(10000);
    }
    delete m_worker;
}

void BenchmarksPage::apply(const MetricsSnapshot &snapshot)
{
    m_cpuModel = snapshot.systemInfo.cpu.model;
    m_logicalCpus = snapshot.logicalCpus;
}

void BenchmarksPage::setTheme(const ThemeTokens &theme)
{
    m_theme = theme;
}

// The benchmark thread is created on the first run, so opening the page never
// spawns one.
void BenchmarksPage::ensureWorker()
{
    if (m_thread) {
        return;
    }
    m_thread = new QThread(this);
    m_worker = new BenchmarkWorker();
    m_worker->moveToThread(m_thread);
    connect(m_thread, &QThread::started, m_worker, &BenchmarkWorker::run);
    connect(m_worker, &BenchmarkWorker::testReady, this,
            &BenchmarksPage::onTestReady);
    connect(m_worker, &BenchmarkWorker::runFinished, this,
            &BenchmarksPage::onRunFinished);
    connect(m_worker, &BenchmarkWorker::runFinished, m_thread, &QThread::quit);
}

void BenchmarksPage::startRun()
{
    if (m_running || (m_thread && m_thread->isRunning())) {
        return;
    }
    ensureWorker();
    m_running = true;
    m_current.clear();
    m_startedIso =
        QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    m_progress->setRange(0, 0);
    m_status->setText(QStringLiteral("Running…"));
    setRunning(true);
    refreshResults();
    m_thread->start();
}

void BenchmarksPage::cancelRun()
{
    if (!m_running) {
        return;
    }
    m_worker->requestCancel();
    m_cancelButton->setEnabled(false);
    m_status->setText(QStringLiteral("Cancelling…"));
}

void BenchmarksPage::onTestReady(const BenchmarkResult &result)
{
    m_current.append(result);
    refreshResults();
    m_status->setText(QStringLiteral("Running test %1: %2")
                          .arg(m_current.size())
                          .arg(result.name));
}

void BenchmarksPage::onRunFinished(bool cancelled)
{
    m_running = false;
    m_progress->setRange(0, 1);
    m_progress->setValue(0);
    setRunning(false);
    refreshResults();
    if (cancelled) {
        m_status->setText(QStringLiteral("Run cancelled after %1 test(s)")
                              .arg(m_current.size()));
        return;
    }
    BenchmarkRun run;
    run.startedIso = m_startedIso;
    run.cpuModel = m_cpuModel;
    run.logicalCpus = m_logicalCpus;
    run.results = m_current;
    m_historyRuns.prepend(run);
    while (m_historyRuns.size() > maxBenchmarkHistoryRuns()) {
        m_historyRuns.removeLast();
    }
    refreshHistory();
    qint64 totalMs = 0;
    for (const BenchmarkResult &result : m_current) {
        totalMs += result.durationMs;
    }
    if (!saveBenchmarkHistory(defaultBenchmarkHistoryPath(), m_historyRuns)) {
        m_status->setText(QStringLiteral("Run complete in %1 s — could not save history")
                              .arg(totalMs / 1000.0, 0, 'f', 1));
        return;
    }
    m_status->setText(QStringLiteral("Run complete in %1 s")
                          .arg(totalMs / 1000.0, 0, 'f', 1));
}

void BenchmarksPage::refreshResults()
{
    m_results->clear();
    for (const BenchmarkResult &result : m_current) {
        auto *item = new QTreeWidgetItem();
        item->setText(0, result.name);
        item->setText(1, scoreText(result));
        item->setText(2, result.detail);
        m_results->addTopLevelItem(item);
    }
}

void BenchmarksPage::refreshHistory()
{
    m_history->clear();
    for (const BenchmarkRun &run : m_historyRuns) {
        auto *item = new QTreeWidgetItem();
        item->setText(0, displayTime(run.startedIso));
        item->setText(1, runScore(run, QStringLiteral("cpu-st")));
        item->setText(2, runScore(run, QStringLiteral("cpu-mt")));
        item->setText(3, runScore(run, QStringLiteral("memory")));
        item->setText(4, runScore(run, QStringLiteral("disk")));
        item->setText(5, runScore(run, QStringLiteral("raster")));
        item->setText(6, runScore(run, QStringLiteral("gpu")));
        m_history->addTopLevelItem(item);
    }
}

void BenchmarksPage::setRunning(bool running)
{
    m_runButton->setEnabled(!running);
    m_cancelButton->setEnabled(running);
}

} // namespace tmog::ui
