#pragma once

#include "core/app_history.h"

#include <QHash>
#include <QString>
#include <QVector>

#include <memory>
#include <optional>

namespace tmog {

enum class Availability {
    Available,
    Pending,
    Unavailable,
    Denied,
};

struct Reading
{
    Availability state = Availability::Unavailable;
    double value = 0.0;
    QString detail;

    static Reading available(double value, QString detail = {});
    static Reading pending(QString detail);
    static Reading unavailable(QString detail);
    static Reading denied(QString detail);

    bool hasValue() const { return state == Availability::Available; }
};

enum class MemoryPressureLevel {
    Normal,
    Warning,
    Critical,
};

struct MemoryTaxonomy
{
    quint64 wiredBytes = 0;
    quint64 compressedBytes = 0;
    quint64 appBytes = 0;
    quint64 cachedBytes = 0;
    quint64 freeBytes = 0;
    quint64 swapBytes = 0;
    quint64 totalBytes = 0;
    // True only when every bucket was measured; otherwise only totalBytes
    // carries meaning and the UI must not render a composition bar.
    bool complete = false;
};

struct TaxonomyInput
{
    quint64 wirePages = 0;
    quint64 compressorPages = 0;
    quint64 internalPages = 0;
    quint64 purgeablePages = 0;
    quint64 externalPages = 0;
    quint64 pageSize = 0;
    quint64 totalRam = 0;
    quint64 swapUsed = 0;
};

struct GpuPState
{
    QString name;
    quint64 residency = 0;
};

struct ThermalSnapshot
{
    Reading cpuDieC;
    Reading gpuDieC;
    Reading ssdC;
    Reading batteryC;

    struct Fan
    {
        double actualRpm = 0.0;
        double targetRpm = 0.0;
        double minRpm = 0.0;
        double maxRpm = 0.0;
    };
    QVector<Fan> fans;
    bool fansAvailable = false;
    QString pressureState;
};

struct PowerSnapshot
{
    Reading macWatts;
    Reading cpuWatts;
    Reading gpuWatts;
    Reading aneWatts;
    Reading batteryFlowW;
    Reading batteryPercent;
    QString batteryState;
};

struct GpuSnapshot
{
    Reading utilization;
    Reading awake;
    Reading clockMHz;
    Reading limitedShare;
};

struct FrequencySnapshot
{
    Reading averageMHz;
    Reading maxMHz;
    quint64 coresSampled = 0;
};

struct CpuInfo
{
    QString model;
    quint32 logical = 0;
    quint32 physical = 0;
    QString topology; // packages/caches summary, platform-phrased
};

struct GpuInfo
{
    QString name;
    QString detail;
};

struct SystemInfoSnapshot
{
    QString osName;
    QString kernel;
    QString arch;
    QString hostname;
    CpuInfo cpu;
    quint64 swapTotal = 0;
    QVector<GpuInfo> gpus;
};

enum class StartupState {
    Enabled,
    Disabled,
    Unknown,
};

struct StartupEntry
{
    QString id;
    QString name;
    QString command;
    QString location;
    QString scope;
    StartupState state = StartupState::Unknown;
};

struct ConnectionInfo
{
    QString protocol; // "TCP" / "UDP"
    QString localAddress;
    quint16 localPort = 0;
    QString remoteAddress; // empty when none (listeners, unconnected UDP)
    quint16 remotePort = 0;
    QString state; // TCP state name; empty for UDP
    quint32 pid = 0; // 0 = owner unknown
};

struct SessionInfo
{
    QString user;
    QString domain; // empty on POSIX
    QString sessionName; // "Console", "RDP-Tcp#0", "tty1", "pts/0"
    QString sessionType; // "Console", "Remote Desktop", "TTY", "Terminal", "SSH", ...
    QString state; // WTS state on Windows, "Active" on POSIX
    qint64 loginWallMs = 0; // 0 = unknown
};

struct UserInfo
{
    QString name;
    QString fullName;
    QString idText; // uid number (POSIX) or privilege (Windows)
    qint64 idSort = 0; // uid, or privilege rank 0/1/2
    QString status; // Enabled/Disabled (Win); Login/No login (POSIX shell)
    int statusRank = 0; // 1 when enabled / has a login shell
    qint64 lastLogonWallMs = 0; // 0 = unknown or never
    QString detail; // comment (Win) or "shell · home" (POSIX)
};

struct ServiceInfo
{
    QString name; // service name, unit name, or job label
    QString displayName;
    QString state; // Running/Stopped/Starting/... display-ready
    QString startup; // Automatic/Manual/Disabled/... display-ready
    QString detail; // start account (Win), sub-state (Linux), plist path (mac)
    bool running = false;
    bool transitional = false; // start/stop pending
};

struct InstalledApp
{
    QString name;
    QString version;
    QString publisher;
    quint64 sizeBytes = 0;
    bool sizeKnown = false;
    QString installDate; // display-ready; empty when unknown
    QString location;
    QString uninstallToken; // opaque "kind:payload" for uninstallApp()
    bool canUninstall = true;
};

struct ProcessInfo
{
    quint32 pid = 0;
    quint64 startToken = 0; // platform identity component; (pid, startToken) is unique
    quint32 ppid = 0;
    QString name;
    std::optional<double> cpuPercent; // % of total machine capacity; null until deltas exist
    quint64 rssBytes = 0;
    quint64 cpuTimeMs = 0;
    int threads = 0; // 0 = unknown
    qint64 startWallMs = 0; // wall-clock start; 0 = unknown
};

struct ProcessCpuKey
{
    quint32 pid = 0;
    quint64 startToken = 0;
    bool operator==(const ProcessCpuKey &other) const = default;
};

inline size_t qHash(const ProcessCpuKey &key, size_t seed = 0)
{
    return qHashMulti(seed, key.pid, key.startToken);
}

class ProcessCpuTracker
{
public:
    // CPU% over the interval, or nullopt on first sight, identity change,
    // stalled clock, or counter reset. wallMs must be monotonic milliseconds.
    std::optional<double> update(quint32 pid, quint64 startToken, quint64 cpuMs, qint64 wallMs);

private:
    struct Entry
    {
        quint64 cpuMs = 0;
        qint64 wallMs = 0;
    };
    QHash<ProcessCpuKey, Entry> m_entries;
    qint64 m_lastPruneMs = 0;
};

struct CoreLoad
{
    QString label; // "CPU 0" … "CPU N-1"
    Reading percent;
};

struct MetricsSnapshot
{
    Reading cpuPercent;
    // Per-logical-processor utilization. Empty when the platform cannot read it.
    QVector<CoreLoad> cores;
    Reading memoryPercent;
    Reading storagePercent;
    Reading networkDownPerSecond;
    Reading networkUpPerSecond;
    Reading diskReadPerSecond;
    Reading diskWritePerSecond;
    Reading processPressure;

    quint64 memoryUsedBytes = 0;
    quint64 memoryTotalBytes = 0;
    quint64 storageUsedBytes = 0;
    quint64 storageTotalBytes = 0;
    quint64 networkDownTotalBytes = 0;
    quint64 networkUpTotalBytes = 0;
    quint64 processCount = 0;
    quint64 runnableCount = 0;
    quint32 logicalCpus = 0;
    QString storageName;
    MemoryTaxonomy memoryTaxonomy;
    Reading memoryPressureIndex;
    // Meaningful only when memoryPressureIndex is Available.
    MemoryPressureLevel pressureLevel = MemoryPressureLevel::Normal;
    qint64 pressureTransitionMs = 0;
    ThermalSnapshot thermal;
    PowerSnapshot power;
    GpuSnapshot gpu;
    FrequencySnapshot frequency;
    SystemInfoSnapshot systemInfo;
    QVector<StartupEntry> startupEntries;
    QVector<ConnectionInfo> connections;
    QVector<AppHistoryEntry> appHistory;
    QVector<SessionInfo> sessions;
    QVector<UserInfo> users;
    QString sessionsError; // empty when the session list is trustworthy
    QString usersError; // empty when the account list is trustworthy
    QVector<ServiceInfo> services;
    QString servicesError; // empty when the service list is trustworthy
    QString servicesScope; // macOS launchd scope; empty elsewhere
    QVector<InstalledApp> apps;
    QString appsError; // empty when the app list is trustworthy
    quint64 uptimeSeconds = 0;
    qint64 bootWallMs = 0;
    QVector<ProcessInfo> processes;
};

class MetricsSampler
{
public:
    explicit MetricsSampler(QString appHistoryPath = defaultAppHistoryPath());
    ~MetricsSampler();

    MetricsSampler(const MetricsSampler &) = delete;
    MetricsSampler &operator=(const MetricsSampler &) = delete;

    MetricsSnapshot sample();
    void resetAppHistory();
    void resetServicesCache();
    void resetAppsCache();
    void reset();

private:
    struct State;
    std::unique_ptr<State> m_state;
};

std::optional<double> percentage(quint64 part, quint64 whole);
std::optional<double> counterRate(quint64 current, quint64 previous, double seconds);

MemoryTaxonomy computeMemoryTaxonomy(const TaxonomyInput &input);

// Raw Windows inputs, all in bytes except the pagefile percentage. Standby
// is the sum of the Reserve/Normal/Core PDH lists; compressed is the Memory
// Compression working set read through PDH (process handles to that
// pseudo-process are refused, so the sampler's own list reports it at zero).
struct WindowsMemoryInput
{
    quint64 totalPhys = 0;
    quint64 availPhys = 0;
    quint64 standbyBytes = 0;
    quint64 modifiedBytes = 0;
    quint64 cacheBytes = 0;
    quint64 kernelNonpagedBytes = 0;
    quint64 compressedBytes = 0;
    double pagefileUsagePct = 0.0;
    quint64 pagefileBytes = 0;
};

MemoryTaxonomy computeWindowsMemoryTaxonomy(const WindowsMemoryInput &input);
double computePressureIndex(MemoryPressureLevel level,
                            quint64 compressed,
                            quint64 swapUsed,
                            quint64 totalRam,
                            double trend);
double trendSignal(double growthBytesPerSecond);
MemoryPressureLevel levelForIndex(double index);
MemoryTaxonomy finalizeTaxonomy(quint64 wiredBytes,
                                quint64 compressedBytes,
                                quint64 appBytes,
                                quint64 cachedBytes,
                                quint64 swapUsed,
                                quint64 totalRam);
QVector<double> decodeGpuFreqTable(const QByteArray &raw);
std::optional<double> gpuEffectiveMHz(const QVector<double> &tableMHz,
                                      const QVector<GpuPState> &states);

QString formatBytes(quint64 bytes);
QString formatRate(double bytesPerSecond);
QString formatPercent(double value);
QString formatRatio(double value);
QString formatTemp(double celsius);
QString formatWatts(double watts);
QString formatMHz(double mhz);
QString formatDuration(qint64 ms);
QString formatCpuTime(quint64 ms);
QString formatStartTime(qint64 wallMs);
QString macTcpStateName(int state);
QString winServiceStateName(int state);
QString winServiceStartupName(int startType, bool delayed);
QString memoryDetailLine(const MetricsSnapshot &snapshot);
QVector<double> taxonomyFractions(const MemoryTaxonomy &taxonomy);
void markMacOnlyUnavailable(MetricsSnapshot &snapshot);
qint64 steadyMs();

} // namespace tmog
