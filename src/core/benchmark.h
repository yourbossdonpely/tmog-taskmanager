#pragma once

#include <QString>
#include <QVector>

#include <atomic>
#include <cstdint>
#include <functional>

namespace tmog {

// Workload sizes for the benchmark suite. Default sizes target a total run of
// a few seconds; smoke sizes finish in well under a second for unit tests.
struct BenchmarkParams
{
    quint64 cpuIterations = 100000000ULL;
    int threadCount = 0; // 0 = QThread::idealThreadCount()
    int memoryMB = 512; // total bytes copied
    int diskMB = 64; // written and read back
    int rasterOps = 120; // 1 MP fill+draw rounds
    int gpuFrames = 240; // 1024x1024 offscreen clears
};

BenchmarkParams defaultBenchmarkParams();
BenchmarkParams smokeBenchmarkParams();

struct BenchmarkResult
{
    QString id; // "cpu-st", "cpu-mt", "memory", "disk", "raster", "gpu"
    QString name;
    bool completed = false;
    double value = 0.0; // meaningful only when completed
    QString unit; // "ops/s", "B/s", "px/s", "frames/s"
    QString detail; // checksum/config on success, reason otherwise
    qint64 durationMs = 0;
};

struct BenchmarkRun
{
    QString startedIso;
    QString cpuModel;
    quint32 logicalCpus = 0;
    QVector<BenchmarkResult> results;
};

using BenchmarkProgress = std::function<void(const BenchmarkResult &)>;

// Runs the full suite synchronously on the calling thread; safe to run on a
// worker thread. Calls onTest after each test. Stops early when cancel is set.
// Every test degrades to completed=false with a reason instead of a zero.
QVector<BenchmarkResult> runBenchmarkSuite(const BenchmarkParams &params,
                                           std::atomic<bool> &cancel,
                                           const BenchmarkProgress &onTest = {});

QString formatBenchmarkScore(double value, const QString &unit);
QString benchmarkMethodology();

int maxBenchmarkHistoryRuns();
QString defaultBenchmarkHistoryPath();
bool saveBenchmarkHistory(const QString &path, const QVector<BenchmarkRun> &runs);
QVector<BenchmarkRun> loadBenchmarkHistory(const QString &path);

} // namespace tmog
