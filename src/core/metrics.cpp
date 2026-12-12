#include "core/metrics.h"

#include "core/app_history.h"
#include "core/metrics_internal.h"

#include <QDateTime>
#include <QStringList>
#include <QSysInfo>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace tmog {

Reading Reading::available(double value, QString detail)
{
    return {Availability::Available, value, std::move(detail)};
}

Reading Reading::pending(QString detail)
{
    return {Availability::Pending, 0.0, std::move(detail)};
}

Reading Reading::unavailable(QString detail)
{
    return {Availability::Unavailable, 0.0, std::move(detail)};
}

Reading Reading::denied(QString detail)
{
    return {Availability::Denied, 0.0, std::move(detail)};
}

struct MetricsSampler::State
{
    explicit State(QString historyPath)
        : appHistory(std::move(historyPath))
    {
    }

    detail::PlatformState platform;
    std::chrono::steady_clock::time_point lastSample;
    bool hasLastSample = false;
    AppHistoryTracker appHistory;
    int samplesSinceSave = 0;
};

MetricsSampler::MetricsSampler(QString appHistoryPath)
    : m_state(std::make_unique<State>(std::move(appHistoryPath)))
{
    m_state->appHistory.load();
}

MetricsSampler::~MetricsSampler()
{
    m_state->appHistory.save();
}

MetricsSnapshot MetricsSampler::sample()
{
    const auto now = std::chrono::steady_clock::now();
    double elapsed = 0.0;
    if (m_state->hasLastSample) {
        elapsed = std::chrono::duration<double>(now - m_state->lastSample).count();
    }
    m_state->hasLastSample = true;
    m_state->lastSample = now;

    MetricsSnapshot snapshot = detail::samplePlatform(m_state->platform, elapsed);
    if (!snapshot.diskReadPerSecond.hasValue() && snapshot.diskReadPerSecond.detail.isEmpty()) {
        snapshot.diskReadPerSecond =
            Reading::unavailable(QStringLiteral("Disk throughput unavailable on this platform"));
    }
    if (!snapshot.diskWritePerSecond.hasValue() && snapshot.diskWritePerSecond.detail.isEmpty()) {
        snapshot.diskWritePerSecond =
            Reading::unavailable(QStringLiteral("Disk throughput unavailable on this platform"));
    }
    snapshot.systemInfo.osName = QSysInfo::prettyProductName();
    snapshot.systemInfo.kernel = QSysInfo::kernelVersion();
    snapshot.systemInfo.arch = QSysInfo::currentCpuArchitecture();
    snapshot.systemInfo.hostname = QSysInfo::machineHostName();
    m_state->appHistory.update(snapshot.processes,
                               QDateTime::currentMSecsSinceEpoch());
    snapshot.appHistory = m_state->appHistory.entries();
    if (++m_state->samplesSinceSave >= 60) {
        m_state->samplesSinceSave = 0;
        m_state->appHistory.save();
    }
    return snapshot;
}

void MetricsSampler::resetAppHistory()
{
    m_state->appHistory.reset();
    m_state->appHistory.save();
}

void MetricsSampler::resetServicesCache()
{
    m_state->platform.servicesEnumMs = 0;
}

void MetricsSampler::resetAppsCache()
{
    m_state->platform.appsEnumMs = 0;
}

void MetricsSampler::reset()
{
    // Note: macOS SMC/IOReport handles are process-lifetime resources by
    // design (the kernel reclaims them on exit). Resetting drops them along
    // with sampler state; reset() is only used by tests, which reopen them.
    m_state->platform = detail::PlatformState{};
    m_state->hasLastSample = false;
    m_state->appHistory.reset();
    m_state->samplesSinceSave = 0;
}

std::optional<double> percentage(quint64 part, quint64 whole)
{
    if (whole == 0) {
        return std::nullopt;
    }
    const double value = 100.0 * static_cast<double>(part) / static_cast<double>(whole);
    return std::clamp(value, 0.0, 100.0);
}

std::optional<double> counterRate(quint64 current, quint64 previous, double seconds)
{
    if (current < previous || seconds <= 0.0) {
        return std::nullopt;
    }
    return static_cast<double>(current - previous) / seconds;
}

QString formatBytes(quint64 bytes)
{
    static const QStringList units{
        QStringLiteral("B"),
        QStringLiteral("KiB"),
        QStringLiteral("MiB"),
        QStringLiteral("GiB"),
        QStringLiteral("TiB"),
        QStringLiteral("PiB"),
    };

    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1024.0 && unit < units.size() - 1) {
        value /= 1024.0;
        ++unit;
    }

    if (unit == 0) {
        return QStringLiteral("%1 B").arg(bytes);
    }
    return QStringLiteral("%1 %2").arg(value, 0, 'f', value < 100.0 ? 1 : 0).arg(units.at(unit));
}

QString formatRate(double bytesPerSecond)
{
    if (!std::isfinite(bytesPerSecond) || bytesPerSecond <= 0.0) {
        return QStringLiteral("0 B/s");
    }
    return formatBytes(static_cast<quint64>(std::llround(bytesPerSecond))) + QStringLiteral("/s");
}

QString formatPercent(double value)
{
    if (!std::isfinite(value)) {
        return QStringLiteral("—");
    }
    const double clamped = std::clamp(value, 0.0, 100.0);
    if (clamped > 0.0 && clamped < 10.0) {
        return QStringLiteral("%1%").arg(clamped, 0, 'f', 1);
    }
    return QStringLiteral("%1%").arg(clamped, 0, 'f', 0);
}

QString formatRatio(double value)
{
    if (!std::isfinite(value) || value < 0.0) {
        return QStringLiteral("—");
    }
    return QStringLiteral("%1×").arg(value, 0, 'f', value < 10.0 ? 2 : 1);
}

QString formatTemp(double celsius)
{
    if (!std::isfinite(celsius)) {
        return QStringLiteral("—");
    }
    return QStringLiteral("%1°C").arg(celsius, 0, 'f', 1);
}

QString formatWatts(double watts)
{
    if (!std::isfinite(watts) || watts < 0.0) {
        return QStringLiteral("—");
    }
    if (watts < 10.0) {
        return QStringLiteral("%1 W").arg(watts, 0, 'f', 1);
    }
    return QStringLiteral("%1 W").arg(watts, 0, 'f', 0);
}

QString formatMHz(double mhz)
{
    if (!std::isfinite(mhz) || mhz < 0.0) {
        return QStringLiteral("—");
    }
    return QStringLiteral("%1 MHz").arg(mhz, 0, 'f', 0);
}

QString formatDuration(qint64 ms)
{
    if (ms < 0) {
        return QStringLiteral("—");
    }
    const qint64 totalSeconds = ms / 1000;
    if (totalSeconds < 60) {
        return QStringLiteral("%1s").arg(totalSeconds);
    }
    if (totalSeconds < 3600) {
        return QStringLiteral("%1m %2s").arg(totalSeconds / 60).arg(totalSeconds % 60);
    }
    if (totalSeconds < 86400) {
        return QStringLiteral("%1h %2m").arg(totalSeconds / 3600).arg((totalSeconds / 60) % 60);
    }
    return QStringLiteral("%1d %2h").arg(totalSeconds / 86400).arg((totalSeconds / 3600) % 24);
}

QString formatCpuTime(quint64 ms)
{
    const quint64 totalSeconds = ms / 1000;
    return QStringLiteral("%1:%2:%3")
        .arg(totalSeconds / 3600)
        .arg((totalSeconds / 60) % 60, 2, 10, QChar('0'))
        .arg(totalSeconds % 60, 2, 10, QChar('0'));
}

QString formatStartTime(qint64 wallMs)
{
    if (wallMs <= 0) {
        return QStringLiteral("—");
    }
    return QDateTime::fromMSecsSinceEpoch(wallMs)
        .toLocalTime()
        .toString(QStringLiteral("MMM d h:mm AP"));
}

QString memoryDetailLine(const MetricsSnapshot &snapshot)
{
    QString detail = snapshot.memoryPercent.detail;
    if (snapshot.memoryPressureIndex.hasValue()) {
        const char *level = "normal";
        switch (snapshot.pressureLevel) {
        case MemoryPressureLevel::Normal:
            level = "normal";
            break;
        case MemoryPressureLevel::Warning:
            level = "warning";
            break;
        case MemoryPressureLevel::Critical:
            level = "critical";
            break;
        }
        detail += QStringLiteral(" · pressure %1 (%2)")
                      .arg(qRound(snapshot.memoryPressureIndex.value))
                      .arg(QString::fromLatin1(level));
    }
    if (snapshot.memoryTaxonomy.complete && snapshot.memoryTaxonomy.swapBytes > 0) {
        detail += QStringLiteral(" · swap %1").arg(formatBytes(snapshot.memoryTaxonomy.swapBytes));
    }
    return detail;
}

QVector<double> taxonomyFractions(const MemoryTaxonomy &taxonomy)
{
    QVector<double> fractions{0.0, 0.0, 0.0, 0.0, 0.0};
    if (!taxonomy.complete || taxonomy.totalBytes == 0) {
        return fractions;
    }
    const double total = static_cast<double>(taxonomy.totalBytes);
    fractions[0] = taxonomy.wiredBytes / total;
    fractions[1] = taxonomy.appBytes / total;
    fractions[2] = taxonomy.compressedBytes / total;
    fractions[3] = taxonomy.cachedBytes / total;
    fractions[4] = taxonomy.freeBytes / total;
    return fractions;
}

void markMacOnlyUnavailable(MetricsSnapshot &snapshot)
{
    const QString reason = QStringLiteral("Not yet implemented on this platform");
    snapshot.thermal.cpuDieC = Reading::unavailable(reason);
    snapshot.thermal.gpuDieC = Reading::unavailable(reason);
    snapshot.thermal.ssdC = Reading::unavailable(reason);
    snapshot.thermal.batteryC = Reading::unavailable(reason);
    snapshot.power.macWatts = Reading::unavailable(reason);
    snapshot.power.cpuWatts = Reading::unavailable(reason);
    snapshot.power.gpuWatts = Reading::unavailable(reason);
    snapshot.power.aneWatts = Reading::unavailable(reason);
    snapshot.power.batteryFlowW = Reading::unavailable(reason);
    snapshot.gpu.utilization = Reading::unavailable(reason);
    snapshot.gpu.awake = Reading::unavailable(reason);
    snapshot.gpu.clockMHz = Reading::unavailable(reason);
    snapshot.gpu.limitedShare = Reading::unavailable(reason);
}

MemoryTaxonomy finalizeTaxonomy(quint64 wiredBytes,
                                quint64 compressedBytes,
                                quint64 appBytes,
                                quint64 cachedBytes,
                                quint64 swapUsed,
                                quint64 totalRam)
{
    MemoryTaxonomy out;
    if (totalRam == 0) {
        return out;
    }
    out.totalBytes = totalRam;
    out.swapBytes = swapUsed;
    out.wiredBytes = wiredBytes;
    out.compressedBytes = compressedBytes;
    out.appBytes = appBytes;
    out.cachedBytes = cachedBytes;
    const quint64 measured = wiredBytes + appBytes + compressedBytes + cachedBytes;
    if (measured <= totalRam) {
        out.freeBytes = totalRam - measured;
        out.complete = true;
        return out;
    }
    // Rare counter overlap: scale the measured slices to fill total RAM so the
    // bar always sums exactly; the rounding remainder lands in cachedBytes.
    const double scale = static_cast<double>(totalRam) / static_cast<double>(measured);
    out.wiredBytes = static_cast<quint64>(wiredBytes * scale);
    out.appBytes = static_cast<quint64>(appBytes * scale);
    out.compressedBytes = static_cast<quint64>(compressedBytes * scale);
    out.cachedBytes = totalRam - out.wiredBytes - out.appBytes - out.compressedBytes;
    out.freeBytes = 0;
    out.complete = true;
    return out;
}

MemoryTaxonomy computeMemoryTaxonomy(const TaxonomyInput &input)
{
    if (input.pageSize == 0) {
        return {};
    }
    const quint64 appPages = input.internalPages >= input.purgeablePages
        ? input.internalPages - input.purgeablePages
        : 0;
    return finalizeTaxonomy(input.wirePages * input.pageSize,
                            input.compressorPages * input.pageSize,
                            appPages * input.pageSize,
                            (input.externalPages + input.purgeablePages) * input.pageSize,
                            input.swapUsed,
                            input.totalRam);
}

MemoryTaxonomy computeWindowsMemoryTaxonomy(const WindowsMemoryInput &input)
{
    if (input.totalPhys == 0) {
        return {};
    }
    // Available RAM is standby + free + zero, so used RAM is everything
    // else; each used-side bucket below is saturated against the remainder
    // so skewed counters can never produce a negative slice.
    const quint64 total = input.totalPhys;
    const quint64 avail = qMin(input.availPhys, total);
    const quint64 used = total - avail;
    const quint64 standby = qMin(input.standbyBytes, total);
    quint64 remainder = used;
    const quint64 wired = qMin(input.kernelNonpagedBytes, remainder);
    remainder -= wired;
    const quint64 compressed = qMin(input.compressedBytes, remainder);
    remainder -= compressed;
    const quint64 modified = qMin(input.modifiedBytes, remainder);
    remainder -= modified;
    const quint64 cache = qMin(input.cacheBytes, remainder);
    remainder -= cache;
    const quint64 app = remainder;
    const quint64 cached = standby + modified + cache;
    quint64 swap = 0;
    if (input.pagefileBytes > 0 && input.pagefileUsagePct > 0.0) {
        swap = static_cast<quint64>(static_cast<double>(input.pagefileBytes)
                                    * input.pagefileUsagePct / 100.0);
    }
    return finalizeTaxonomy(wired, compressed, app, cached, swap, total);
}

MemoryPressureLevel levelForIndex(double index)
{
    if (index <= 33.0) {
        return MemoryPressureLevel::Normal;
    }
    if (index <= 66.0) {
        return MemoryPressureLevel::Warning;
    }
    return MemoryPressureLevel::Critical;
}

double trendSignal(double growthBytesPerSecond)
{
    return std::clamp(growthBytesPerSecond / 50'000'000.0, 0.0, 1.0);
}

double computePressureIndex(MemoryPressureLevel level,
                            quint64 compressed,
                            quint64 swapUsed,
                            quint64 totalRam,
                            double trend)
{
    double floor = 0.0;
    switch (level) {
    case MemoryPressureLevel::Normal:
        floor = 0.0;
        break;
    case MemoryPressureLevel::Warning:
        floor = 34.0;
        break;
    case MemoryPressureLevel::Critical:
        floor = 67.0;
        break;
    }
    double compression = 0.0;
    double swap = 0.0;
    if (totalRam > 0) {
        compression =
            std::min((static_cast<double>(compressed) / totalRam) / 0.5, 1.0);
        swap = std::min(static_cast<double>(swapUsed) / totalRam, 1.0);
    }
    const double signal = std::clamp(
        0.5 * compression + 0.3 * swap + 0.2 * std::clamp(trend, 0.0, 1.0), 0.0, 1.0);
    return std::clamp(floor + signal * 33.0, 0.0, 100.0);
}

QVector<double> decodeGpuFreqTable(const QByteArray &raw)
{
    QVector<double> table;
    const auto *bytes = reinterpret_cast<const uint8_t *>(raw.constData());
    const qsizetype entries = raw.size() / 8;
    for (qsizetype i = 0; i < entries; ++i) {
        const uint8_t *entry = bytes + i * 8;
        const uint32_t hz = uint32_t(entry[0]) | (uint32_t(entry[1]) << 8)
            | (uint32_t(entry[2]) << 16) | (uint32_t(entry[3]) << 24);
        if (hz == 0) {
            continue; // OFF entry and any unnamed zero slots
        }
        table.append(hz / 1'000'000.0);
    }
    return table;
}

std::optional<double> gpuEffectiveMHz(const QVector<double> &tableMHz,
                                      const QVector<GpuPState> &states)
{
    quint64 awake = 0;
    quint64 named = 0;
    double weighted = 0.0;
    for (const GpuPState &state : states) {
        if (state.name.compare(QStringLiteral("OFF"), Qt::CaseInsensitive) == 0) {
            continue;
        }
        awake += state.residency;
        bool ok = false;
        int index = -1;
        if (state.name.size() > 1
            && (state.name.startsWith(QLatin1Char('P'))
                || state.name.startsWith(QLatin1Char('p')))) {
            index = state.name.sliced(1).toInt(&ok);
        }
        if (ok && index >= 1 && index <= tableMHz.size()) {
            named += state.residency;
            weighted += tableMHz.at(index - 1) * static_cast<double>(state.residency);
        }
    }
    if (awake == 0 || named == 0) {
        return std::nullopt;
    }
    const double unnamedShare =
        static_cast<double>(awake - named) / static_cast<double>(awake);
    if (unnamedShare > 0.01) {
        return std::nullopt;
    }
    return weighted / static_cast<double>(named);
}

qint64 steadyMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::optional<double> ProcessCpuTracker::update(quint32 pid,
                                                quint64 startToken,
                                                quint64 cpuMs,
                                                qint64 wallMs)
{
    if (wallMs - m_lastPruneMs > 5000) {
        m_lastPruneMs = wallMs;
        for (auto it = m_entries.begin(); it != m_entries.end();) {
            if (wallMs - it->wallMs > 60000) {
                it = m_entries.erase(it);
            } else {
                ++it;
            }
        }
    }
    const ProcessCpuKey key{pid, startToken};
    const auto it = m_entries.find(key);
    if (it == m_entries.end()) {
        m_entries.insert(key, Entry{cpuMs, wallMs});
        return std::nullopt;
    }
    const quint64 prevCpu = it->cpuMs;
    const qint64 prevWall = it->wallMs;
    it->cpuMs = cpuMs;
    it->wallMs = wallMs;
    if (cpuMs < prevCpu || wallMs <= prevWall) {
        return std::nullopt;
    }
    const double percent = 100.0 * static_cast<double>(cpuMs - prevCpu)
        / static_cast<double>(wallMs - prevWall);
    return qMax(0.0, percent);
}

QString macTcpStateName(int state)
{
    // BSD TCP_ALIAS... no: TCP FSM states from <netinet/tcp_fsm.h>, TCPS_*.
    switch (state) {
    case 0:
        return QStringLiteral("CLOSED");
    case 1:
        return QStringLiteral("LISTEN");
    case 2:
        return QStringLiteral("SYN_SENT");
    case 3:
        return QStringLiteral("SYN_RECEIVED");
    case 4:
        return QStringLiteral("ESTABLISHED");
    case 5:
        return QStringLiteral("CLOSE_WAIT");
    case 6:
        return QStringLiteral("FIN_WAIT_1");
    case 7:
        return QStringLiteral("CLOSING");
    case 8:
        return QStringLiteral("LAST_ACK");
    case 9:
        return QStringLiteral("FIN_WAIT_2");
    case 10:
        return QStringLiteral("TIME_WAIT");
    default:
        return QStringLiteral("UNKNOWN");
    }
}

QString winServiceStateName(int state)
{
    // SERVICE_* constants from <winsvc.h>, as raw ints so this stays
    // testable without Windows headers.
    switch (state) {
    case 1: // SERVICE_STOPPED
        return QStringLiteral("Stopped");
    case 2: // SERVICE_START_PENDING
        return QStringLiteral("Starting");
    case 3: // SERVICE_STOP_PENDING
        return QStringLiteral("Stopping");
    case 4: // SERVICE_RUNNING
        return QStringLiteral("Running");
    case 5: // SERVICE_CONTINUE_PENDING
        return QStringLiteral("Resuming");
    case 6: // SERVICE_PAUSE_PENDING
        return QStringLiteral("Pausing");
    case 7: // SERVICE_PAUSED
        return QStringLiteral("Paused");
    default:
        return QStringLiteral("Unknown");
    }
}

QString winServiceStartupName(int startType, bool delayed)
{
    switch (startType) {
    case 0: // SERVICE_BOOT_START
        return QStringLiteral("Boot");
    case 1: // SERVICE_SYSTEM_START
        return QStringLiteral("System");
    case 2: // SERVICE_AUTO_START
        return delayed ? QStringLiteral("Automatic (Delayed)")
                       : QStringLiteral("Automatic");
    case 3: // SERVICE_DEMAND_START
        return QStringLiteral("Manual");
    case 4: // SERVICE_DISABLED
        return QStringLiteral("Disabled");
    default:
        return QStringLiteral("Unknown");
    }
}

} // namespace tmog
