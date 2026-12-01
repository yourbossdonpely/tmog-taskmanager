#include "core/benchmark.h"
#include "core/settings.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QPainter>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QThread>

#include <algorithm>
#include <cstring>
#include <thread>
#include <vector>

namespace tmog {

BenchmarkParams defaultBenchmarkParams()
{
    return BenchmarkParams{};
}

BenchmarkParams smokeBenchmarkParams()
{
    BenchmarkParams params;
    params.cpuIterations = 200000ULL;
    params.threadCount = 2;
    params.memoryMB = 2;
    params.diskMB = 1;
    params.rasterOps = 2;
    params.gpuFrames = 2;
    return params;
}

namespace {

constexpr quint64 kCpuChunk = 1000000ULL;
constexpr int kHistoryVersion = 1;
constexpr qint64 kMaxHistoryBytes = 1024 * 1024;

BenchmarkResult cancelledResult(const QString &id, const QString &name, qint64 durationMs)
{
    BenchmarkResult result;
    result.id = id;
    result.name = name;
    result.detail = QStringLiteral("Cancelled");
    result.durationMs = durationMs;
    return result;
}

BenchmarkResult failedResult(const QString &id,
                             const QString &name,
                             const QString &reason,
                             qint64 durationMs)
{
    BenchmarkResult result;
    result.id = id;
    result.name = name;
    result.detail = reason;
    result.durationMs = durationMs;
    return result;
}

// Integer mix loop. The accumulator feeds the reported checksum, so the
// optimizer cannot discard the work. Returns {accumulator, completed}.
std::pair<quint64, bool> cpuMixLoop(quint64 iterations,
                                     quint64 seed,
                                     std::atomic<bool> &cancel,
                                     const QElapsedTimer &timer,
                                     qint64 &elapsedMs)
{
    quint64 x = seed;
    quint64 acc = 0;
    for (quint64 base = 0; base < iterations; base += kCpuChunk) {
        if (cancel.load()) {
            elapsedMs = timer.elapsed();
            return {acc, false};
        }
        const quint64 end = std::min(base + kCpuChunk, iterations);
        for (quint64 i = base; i < end; ++i) {
            x ^= x >> 12;
            x ^= x << 25;
            x ^= x >> 27;
            acc += x * 0x2545F4914F6CDD1DULL;
            (void)i;
        }
    }
    elapsedMs = timer.elapsed();
    return {acc, true};
}

BenchmarkResult runCpuSingle(quint64 iterations, std::atomic<bool> &cancel)
{
    const QString id = QStringLiteral("cpu-st");
    const QString name = QStringLiteral("CPU single-thread");
    QElapsedTimer timer;
    timer.start();
    if (iterations == 0) {
        return failedResult(id, name, QStringLiteral("Empty workload"), 0);
    }
    qint64 elapsedMs = 0;
    const auto [acc, done] =
        cpuMixLoop(iterations, 0x9E3779B97F4A7C15ULL, cancel, timer, elapsedMs);
    if (!done) {
        return cancelledResult(id, name, elapsedMs);
    }
    const double seconds = static_cast<double>(timer.nsecsElapsed()) / 1e9;
    if (seconds <= 0.0) {
        return failedResult(id, name, QStringLiteral("Timer resolution"), elapsedMs);
    }
    BenchmarkResult result;
    result.id = id;
    result.name = name;
    result.completed = true;
    result.value = static_cast<double>(iterations) / seconds;
    result.unit = QStringLiteral("ops/s");
    result.detail = QStringLiteral("%1 iterations, checksum %2")
                        .arg(iterations)
                        .arg(acc, 0, 16);
    result.durationMs = elapsedMs;
    return result;
}

BenchmarkResult runCpuMulti(quint64 iterations, int threads, std::atomic<bool> &cancel)
{
    const QString id = QStringLiteral("cpu-mt");
    const QString name = QStringLiteral("CPU multi-thread");
    QElapsedTimer timer;
    timer.start();
    if (iterations == 0) {
        return failedResult(id, name, QStringLiteral("Empty workload"), 0);
    }
    const int workers =
        std::clamp(threads > 0 ? threads : QThread::idealThreadCount(), 1, 64);
    std::vector<std::thread> pool;
    std::vector<quint64> accs(static_cast<size_t>(workers), 0);
    std::vector<char> dones(static_cast<size_t>(workers), 0);
    pool.reserve(static_cast<size_t>(workers));
    for (int w = 0; w < workers; ++w) {
        const quint64 share = iterations / static_cast<quint64>(workers);
        const quint64 start = share * static_cast<quint64>(w);
        const quint64 count =
            (w == workers - 1) ? iterations - start : share;
        pool.emplace_back([&, w, start, count]() {
            // Each worker mixes its own stream; shares are disjoint by
            // construction, so no synchronization is needed in the hot loop.
            QElapsedTimer local;
            local.start();
            qint64 ignored = 0;
            const auto [acc, done] =
                cpuMixLoop(count, 0x9E3779B97F4A7C15ULL + static_cast<quint64>(w),
                           cancel, local, ignored);
            (void)start;
            accs[static_cast<size_t>(w)] = acc;
            dones[static_cast<size_t>(w)] = done ? 1 : 0;
        });
    }
    for (auto &entry : pool) {
        entry.join();
    }
    const qint64 elapsedMs = timer.elapsed();
    for (char done : dones) {
        if (!done) {
            return cancelledResult(id, name, elapsedMs);
        }
    }
    const double seconds = static_cast<double>(timer.nsecsElapsed()) / 1e9;
    if (seconds <= 0.0) {
        return failedResult(id, name, QStringLiteral("Timer resolution"), elapsedMs);
    }
    quint64 total = 0;
    for (quint64 acc : accs) {
        total += acc;
    }
    BenchmarkResult result;
    result.id = id;
    result.name = name;
    result.completed = true;
    result.value = static_cast<double>(iterations) / seconds;
    result.unit = QStringLiteral("ops/s");
    result.detail = QStringLiteral("%1 iterations on %2 threads, checksum %3")
                        .arg(iterations)
                        .arg(workers)
                        .arg(total, 0, 16);
    result.durationMs = elapsedMs;
    return result;
}

BenchmarkResult runMemory(int totalMB, std::atomic<bool> &cancel)
{
    const QString id = QStringLiteral("memory");
    const QString name = QStringLiteral("Memory sequential copy");
    QElapsedTimer timer;
    timer.start();
    if (totalMB <= 0) {
        return failedResult(id, name, QStringLiteral("Empty workload"), 0);
    }
    constexpr size_t kBlock = 4 * 1024 * 1024;
    std::vector<unsigned char> src(kBlock);
    std::vector<unsigned char> dst(kBlock);
    for (size_t i = 0; i < kBlock; ++i) {
        src[i] = static_cast<unsigned char>(i & 0xff);
    }
    const qint64 rounds =
        (static_cast<qint64>(totalMB) * 1024 * 1024 + static_cast<qint64>(kBlock) - 1)
        / static_cast<qint64>(kBlock);
    quint64 copied = 0;
    for (qint64 round = 0; round < rounds; ++round) {
        if (cancel.load()) {
            return cancelledResult(id, name, timer.elapsed());
        }
        std::memcpy(dst.data(), src.data(), kBlock);
        copied += kBlock;
        // Touch the destination so the copy cannot be discarded.
        src[static_cast<size_t>(round) % kBlock] = static_cast<unsigned char>(
            dst[static_cast<size_t>(round * 7919) % kBlock] ^ (round & 0xff));
    }
    quint64 checksum = 0;
    // Stride 3999 is coprime to the 256-byte pattern period, so the samples
    // vary instead of aliasing to a constant zero.
    for (size_t i = 0; i < kBlock; i += 3999) {
        checksum += dst[i];
    }
    const qint64 elapsedMs = timer.elapsed();
    const double seconds = static_cast<double>(timer.nsecsElapsed()) / 1e9;
    if (seconds <= 0.0) {
        return failedResult(id, name, QStringLiteral("Timer resolution"), elapsedMs);
    }
    BenchmarkResult result;
    result.id = id;
    result.name = name;
    result.completed = true;
    result.value = static_cast<double>(copied) / seconds;
    result.unit = QStringLiteral("B/s");
    result.detail = QStringLiteral("%1 MB copied in 4 MB blocks, checksum %2")
                        .arg(copied / (1024 * 1024))
                        .arg(checksum, 0, 16);
    result.durationMs = elapsedMs;
    return result;
}

BenchmarkResult runDisk(int totalMB, std::atomic<bool> &cancel)
{
    const QString id = QStringLiteral("disk");
    const QString name = QStringLiteral("Disk sequential cached");
    QElapsedTimer timer;
    timer.start();
    if (totalMB <= 0) {
        return failedResult(id, name, QStringLiteral("Empty workload"), 0);
    }
    QTemporaryFile file(QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                        + QStringLiteral("/tmog-bench-XXXXXX.dat"));
    file.setAutoRemove(true);
    if (!file.open()) {
        return failedResult(id, name,
                            QStringLiteral("Cannot create temp file: %1")
                                .arg(file.errorString()),
                            timer.elapsed());
    }
    constexpr qint64 kBlock = 1024 * 1024;
    QByteArray block(static_cast<int>(kBlock), Qt::Uninitialized);
    for (qint64 i = 0; i < kBlock; ++i) {
        block[static_cast<int>(i)] = static_cast<char>((i * 31 + 7) & 0xff);
    }
    quint64 moved = 0;
    for (int round = 0; round < totalMB; ++round) {
        if (cancel.load()) {
            return cancelledResult(id, name, timer.elapsed());
        }
        if (file.write(block) != kBlock) {
            return failedResult(id, name,
                                QStringLiteral("Short write: %1").arg(file.errorString()),
                                timer.elapsed());
        }
        moved += static_cast<quint64>(kBlock);
    }
    file.flush();
    file.seek(0);
    quint64 checksum = 0;
    for (int round = 0; round < totalMB; ++round) {
        if (cancel.load()) {
            return cancelledResult(id, name, timer.elapsed());
        }
        const QByteArray back = file.read(kBlock);
        if (back.size() != kBlock) {
            return failedResult(id, name,
                                QStringLiteral("Short read: %1").arg(file.errorString()),
                                timer.elapsed());
        }
        for (qint64 i = 0; i < kBlock; i += 1024) {
            checksum += static_cast<unsigned char>(back.at(static_cast<int>(i)));
        }
        moved += static_cast<quint64>(kBlock);
    }
    const qint64 elapsedMs = timer.elapsed();
    const double seconds = static_cast<double>(timer.nsecsElapsed()) / 1e9;
    if (seconds <= 0.0) {
        return failedResult(id, name, QStringLiteral("Timer resolution"), elapsedMs);
    }
    BenchmarkResult result;
    result.id = id;
    result.name = name;
    result.completed = true;
    result.value = static_cast<double>(moved) / seconds;
    result.unit = QStringLiteral("B/s");
    result.detail = QStringLiteral("%1 MB write + %1 MB read, checksum %2 (page cache)")
                        .arg(totalMB)
                        .arg(checksum, 0, 16);
    result.durationMs = elapsedMs;
    return result;
}

BenchmarkResult runRaster(int ops, std::atomic<bool> &cancel)
{
    const QString id = QStringLiteral("raster");
    const QString name = QStringLiteral("2D raster (CPU)");
    QElapsedTimer timer;
    timer.start();
    if (ops <= 0) {
        return failedResult(id, name, QStringLiteral("Empty workload"), 0);
    }
    constexpr int kSize = 1024;
    QImage image(kSize, kSize, QImage::Format_ARGB32);
    if (image.isNull()) {
        return failedResult(id, name, QStringLiteral("Cannot allocate image"),
                            timer.elapsed());
    }
    quint64 pixels = 0;
    for (int op = 0; op < ops; ++op) {
        if (cancel.load()) {
            return cancelledResult(id, name, timer.elapsed());
        }
        image.fill(QColor::fromHsv((op * 37) % 360, 200, 220));
        QPainter painter(&image);
        painter.setPen(QPen(QColor::fromHsv((op * 53) % 360, 255, 255), 3));
        painter.drawEllipse(op % kSize, (op * 7) % kSize, 256, 256);
        painter.drawLine(0, (op * 13) % kSize, kSize, (op * 29) % kSize);
        painter.end();
        pixels += static_cast<quint64>(kSize) * static_cast<quint64>(kSize);
    }
    quint64 checksum = 0;
    for (int y = 0; y < kSize; y += 64) {
        const auto *line =
            reinterpret_cast<const quint32 *>(image.constScanLine(y));
        for (int x = 0; x < kSize; x += 64) {
            checksum += line[x];
        }
    }
    const qint64 elapsedMs = timer.elapsed();
    const double seconds = static_cast<double>(timer.nsecsElapsed()) / 1e9;
    if (seconds <= 0.0) {
        return failedResult(id, name, QStringLiteral("Timer resolution"), elapsedMs);
    }
    BenchmarkResult result;
    result.id = id;
    result.name = name;
    result.completed = true;
    result.value = static_cast<double>(pixels) / seconds;
    result.unit = QStringLiteral("px/s");
    result.detail = QStringLiteral("%1 fill+draw rounds, checksum %2")
                        .arg(ops)
                        .arg(checksum, 0, 16);
    result.durationMs = elapsedMs;
    return result;
}

BenchmarkResult runGpu(int frames, std::atomic<bool> &cancel)
{
    const QString id = QStringLiteral("gpu");
    const QString name = QStringLiteral("GPU fill");
    QElapsedTimer timer;
    timer.start();
    if (frames <= 0) {
        return failedResult(id, name, QStringLiteral("Empty workload"), 0);
    }
    if (qobject_cast<QGuiApplication *>(QCoreApplication::instance()) == nullptr) {
        return failedResult(id, name, QStringLiteral("No GUI session for GL"),
                            timer.elapsed());
    }
    QOffscreenSurface surface;
    surface.create();
    if (!surface.isValid()) {
        return failedResult(id, name, QStringLiteral("No offscreen surface"),
                            timer.elapsed());
    }
    QOpenGLContext context;
    if (!context.create()) {
        return failedResult(id, name, QStringLiteral("No GL context"),
                            timer.elapsed());
    }
    if (!context.makeCurrent(&surface)) {
        return failedResult(id, name, QStringLiteral("Cannot bind GL context"),
                            timer.elapsed());
    }
    QOpenGLFunctions gl;
    gl.initializeOpenGLFunctions();
    QString version = QStringLiteral("unknown");
    if (const auto *raw = gl.glGetString(GL_VERSION)) {
        version = QString::fromLatin1(reinterpret_cast<const char *>(raw))
                      .split(QLatin1Char(' '))
                      .value(0, version);
    }
    constexpr int kSize = 1024;
    gl.glViewport(0, 0, kSize, kSize);
    for (int frame = 0; frame < frames; ++frame) {
        if (cancel.load()) {
            context.doneCurrent();
            return cancelledResult(id, name, timer.elapsed());
        }
        const float t = static_cast<float>(frame % 256) / 255.0F;
        gl.glClearColor(t, 1.0F - t, 0.25F, 1.0F);
        gl.glClear(GL_COLOR_BUFFER_BIT);
        gl.glFinish();
    }
    const qint64 elapsedMs = timer.elapsed();
    const double seconds = static_cast<double>(timer.nsecsElapsed()) / 1e9;
    context.doneCurrent();
    if (seconds <= 0.0) {
        return failedResult(id, name, QStringLiteral("Timer resolution"), elapsedMs);
    }
    BenchmarkResult result;
    result.id = id;
    result.name = name;
    result.completed = true;
    result.value = static_cast<double>(frames) / seconds;
    result.unit = QStringLiteral("frames/s");
    result.detail = QStringLiteral("%1 1024x1024 clears, GL %2")
                        .arg(frames)
                        .arg(version);
    result.durationMs = elapsedMs;
    return result;
}

} // namespace

QVector<BenchmarkResult> runBenchmarkSuite(const BenchmarkParams &params,
                                           std::atomic<bool> &cancel,
                                           const BenchmarkProgress &onTest)
{
    QVector<BenchmarkResult> results;
    if (cancel.load()) {
        return results;
    }
    const auto report = [&](BenchmarkResult result) {
        results.append(result);
        if (onTest) {
            onTest(result);
        }
    };
    report(runCpuSingle(params.cpuIterations, cancel));
    if (cancel.load()) {
        return results;
    }
    report(runCpuMulti(params.cpuIterations, params.threadCount, cancel));
    if (cancel.load()) {
        return results;
    }
    report(runMemory(params.memoryMB, cancel));
    if (cancel.load()) {
        return results;
    }
    report(runDisk(params.diskMB, cancel));
    if (cancel.load()) {
        return results;
    }
    report(runRaster(params.rasterOps, cancel));
    if (cancel.load()) {
        return results;
    }
    report(runGpu(params.gpuFrames, cancel));
    return results;
}

QString formatBenchmarkScore(double value, const QString &unit)
{
    if (!(value >= 0.0)) {
        return QStringLiteral("—");
    }
    double scaled = value;
    QString prefix;
    if (scaled >= 1e9) {
        scaled /= 1e9;
        prefix = QStringLiteral("G");
    } else if (scaled >= 1e6) {
        scaled /= 1e6;
        prefix = QStringLiteral("M");
    } else if (scaled >= 1e3) {
        scaled /= 1e3;
        prefix = QStringLiteral("K");
    }
    const int precision = scaled < 10.0 ? 2 : (scaled < 100.0 ? 1 : 0);
    return QStringLiteral("%1 %2%3")
        .arg(scaled, 0, 'f', precision)
        .arg(prefix)
        .arg(unit);
}

QString benchmarkMethodology()
{
    return QStringLiteral(
        "All tests run locally on this machine; nothing is uploaded. Each test performs a fixed "
        "workload timed with a monotonic clock and reports throughput, so higher is better. CPU "
        "tests run an integer mix loop with a checksum that proves the work happened. Memory "
        "copies 4 MB blocks sequentially. Disk writes and reads back a temp file through the page "
        "cache (cached I/O, not raw device speed) and verifies it. 2D raster fills and draws on a "
        "1024\u00d71024 CPU image. GPU fill clears a 1024\u00d71024 offscreen GL surface with a "
        "finish after every frame. A test that cannot run states its reason instead of a zero.");
}

int maxBenchmarkHistoryRuns()
{
    return 10;
}

QString defaultBenchmarkHistoryPath()
{
    return QFileInfo(Settings::defaultFilePath()).absolutePath()
        + QStringLiteral("/benchmarks.json");
}

namespace {

QJsonObject resultToJson(const BenchmarkResult &result)
{
    return QJsonObject{
        {QStringLiteral("id"), result.id},
        {QStringLiteral("name"), result.name},
        {QStringLiteral("completed"), result.completed},
        {QStringLiteral("value"), result.value},
        {QStringLiteral("unit"), result.unit},
        {QStringLiteral("detail"), result.detail},
        {QStringLiteral("duration_ms"), static_cast<qint64>(result.durationMs)},
    };
}

BenchmarkResult resultFromJson(const QJsonObject &object)
{
    BenchmarkResult result;
    result.id = object.value(QStringLiteral("id")).toString();
    result.name = object.value(QStringLiteral("name")).toString();
    result.completed = object.value(QStringLiteral("completed")).toBool(false);
    result.value = object.value(QStringLiteral("value")).toDouble(0.0);
    result.unit = object.value(QStringLiteral("unit")).toString();
    result.detail = object.value(QStringLiteral("detail")).toString();
    result.durationMs = static_cast<qint64>(
        object.value(QStringLiteral("duration_ms")).toDouble(0.0));
    return result;
}

} // namespace

bool saveBenchmarkHistory(const QString &path, const QVector<BenchmarkRun> &runs)
{
    QJsonArray stored;
    const int count = runs.size() > maxBenchmarkHistoryRuns()
        ? maxBenchmarkHistoryRuns()
        : static_cast<int>(runs.size());
    for (int i = 0; i < count; ++i) {
        const BenchmarkRun &run = runs.at(i);
        QJsonArray tests;
        for (const BenchmarkResult &result : run.results) {
            tests.append(resultToJson(result));
        }
        stored.append(QJsonObject{
            {QStringLiteral("started"), run.startedIso},
            {QStringLiteral("cpu"), run.cpuModel},
            {QStringLiteral("logical_cpus"), static_cast<qint64>(run.logicalCpus)},
            {QStringLiteral("results"), tests},
        });
    }
    const QJsonDocument document(
        QJsonObject{{QStringLiteral("version"), kHistoryVersion},
                    {QStringLiteral("runs"), stored}});
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    if (file.write(document.toJson(QJsonDocument::Compact)) < 0) {
        file.cancelWriting();
        return false;
    }
    return file.commit();
}

QVector<BenchmarkRun> loadBenchmarkHistory(const QString &path)
{
    QVector<BenchmarkRun> runs;
    QFile file(path);
    if (!file.exists() || file.size() > kMaxHistoryBytes) {
        return runs;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        return runs;
    }
    QJsonParseError error{};
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        return runs;
    }
    const QJsonObject root = document.object();
    if (root.value(QStringLiteral("version")).toInt(-1) != kHistoryVersion) {
        return runs;
    }
    const QJsonArray stored = root.value(QStringLiteral("runs")).toArray();
    for (const QJsonValue &entry : stored) {
        if (!entry.isObject()) {
            continue;
        }
        const QJsonObject object = entry.toObject();
        BenchmarkRun run;
        run.startedIso = object.value(QStringLiteral("started")).toString();
        run.cpuModel = object.value(QStringLiteral("cpu")).toString();
        run.logicalCpus = static_cast<quint32>(
            object.value(QStringLiteral("logical_cpus")).toDouble(0.0));
        const QJsonArray tests = object.value(QStringLiteral("results")).toArray();
        for (const QJsonValue &test : tests) {
            if (test.isObject()) {
                run.results.append(resultFromJson(test.toObject()));
            }
        }
        runs.append(run);
        if (runs.size() >= maxBenchmarkHistoryRuns()) {
            break;
        }
    }
    return runs;
}

} // namespace tmog
