#pragma once

#include "core/metrics.h"
#include "core/metrics_parse.h"
#include "core/smc.h"

#include <QByteArray>

namespace tmog::detail {

struct PlatformState
{
    bool hasCpu = false;
    CpuTimes cpu;

    bool hasNetwork = false;
    quint64 networkReceive = 0;
    quint64 networkTransmit = 0;

    bool hasDisk = false;
    quint64 diskReadBytes = 0;
    quint64 diskWriteBytes = 0;

    // Per-logical-processor totals for the previous sample (Linux/macOS).
    bool hasCoreCpu = false;
    QVector<CpuTimes> coreCpu;

    bool hasPressure = false;
    quint64 pressurePrevLoad = 0;
    int pressurePrevLevel = 0;
    ProcessCpuTracker cpuTracker;
    qint64 startupEnumMs = 0;
    QVector<StartupEntry> startupCache;
    qint64 usersEnumMs = 0;
    QVector<UserInfo> usersCache;
    QString usersErrorCache;
    qint64 servicesEnumMs = 0;
    QVector<ServiceInfo> servicesCache;
    QString servicesErrorCache;
    qint64 appsEnumMs = 0;
    QVector<InstalledApp> appsCache;
    QString appsErrorCache;

#if defined(Q_OS_MACOS)
    // Apple SMC / IOReport slow-provider state (macOS only).
    uint64_t smcConnection = 0;
    QVector<SmcDiscoveredKey> smcKeys;
    int smcFanCount = 0;
    double smcTimeSinceSweep = 1e9;
    double smcTimeSinceDiscovery = 1e9;
    bool smcDiscoveryIncomplete = true;
    bool smcEnumerated = false;
    ThermalSnapshot smcCached;
    bool smcHasCache = false;
    QString smcLastError;

    struct IorSubState
    {
        void *sub = nullptr;
        void *channels = nullptr;
        const void *prev = nullptr;
    };
    IorSubState iorEnergy;
    IorSubState iorGpuPerf;
    IorSubState iorGpuLimits;
    QByteArray iorFreqTable;
    bool iorFreqTableTried = false;
    QVector<LaunchdPlist> servicesPlistCache;
    QHash<QString, bool> servicesPlistDisabledCache;
    qint64 servicesPlistEnumMs = 0;
#endif

#if defined(Q_OS_WIN)
    quint64 winIdle = 0;
    quint64 winKernel = 0;
    quint64 winUser = 0;
    void *pdhFreqQuery = nullptr;
    void *pdhFreqCounter = nullptr;
    bool pdhFreqPrimed = false;

    struct WinCoreTimes
    {
        quint64 idle = 0;
        quint64 kernel = 0;
        quint64 user = 0;
    };
    bool winHasCores = false;
    QVector<WinCoreTimes> winCores;

    struct WinPdhCounter
    {
        const wchar_t *path = nullptr;
        void *query = nullptr;
        void *counter = nullptr;
        bool primed = false;
    };
    WinPdhCounter winGpuEngine;
    WinPdhCounter winThermalZone;
    WinPdhCounter winStandbyReserve;
    WinPdhCounter winStandbyNormal;
    WinPdhCounter winStandbyCore;
    WinPdhCounter winModifiedList;
    WinPdhCounter winCacheBytes;
    WinPdhCounter winPagefileUsage;
    WinPdhCounter winCompressionWs;
    WinPdhCounter winDiskRead;
    WinPdhCounter winDiskWrite;
    void *winWbemServices = nullptr;
    bool winWbemTried = false;
#endif
};

MetricsSnapshot samplePlatform(PlatformState &state, double elapsedSeconds);
void readStartup(PlatformState &state, MetricsSnapshot &snapshot);
void readUsers(PlatformState &state, MetricsSnapshot &snapshot);
void readServices(PlatformState &state, MetricsSnapshot &snapshot);
void readInstalledApps(PlatformState &state, MetricsSnapshot &snapshot);
#if !defined(Q_OS_WIN)
void readUtmpxSessions(MetricsSnapshot &snapshot);
QVector<UserInfo> enumerateUsersMac(QString &error);
#endif
QVector<StartupEntry> enumerateStartupWin();
QVector<StartupEntry> enumerateStartupMac();
QVector<StartupEntry> enumerateStartupLinux();

#if defined(Q_OS_MACOS)
extern "C" int tmog_thermalState();
#endif

} // namespace tmog::detail
