#ifndef _WIN32_WINNT
#  define _WIN32_WINNT 0x0601
#endif
#ifndef NTDDI_VERSION
#  define NTDDI_VERSION 0x06010000
#endif

#include "core/metrics_internal.h"

#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QThread>
#include <QString>

#include <winsock2.h>
#include <ws2ipdef.h>
#include <windows.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <dxgi.h>
#include <psapi.h>
#include <lmaccess.h>
#include <lmapibuf.h>
#include <lmerr.h>
#include <winsvc.h>
#include <wtsapi32.h>
#include <wbemidl.h>

#pragma comment(lib, "wbemuuid.lib")

#include <cstring>
#include <vector>
#include <tlhelp32.h>

namespace tmog::detail {

namespace {

quint64 fileTimeValue(const FILETIME &time)
{
    ULARGE_INTEGER value;
    value.LowPart = time.dwLowDateTime;
    value.HighPart = time.dwHighDateTime;
    return value.QuadPart;
}

void readStorage(MetricsSnapshot &snapshot)
{
    wchar_t windowsDirectory[MAX_PATH]{};
    QString root = QStringLiteral("C:\\");
    if (GetWindowsDirectoryW(windowsDirectory, MAX_PATH) > 0) {
        root = QString::fromWCharArray(windowsDirectory, 3);
        if (!root.endsWith(QLatin1Char('\\'))) {
            root.append(QLatin1Char('\\'));
        }
    }

    ULARGE_INTEGER totalBytes{};
    ULARGE_INTEGER freeBytes{};
    if (!GetDiskFreeSpaceExW(reinterpret_cast<LPCWSTR>(root.utf16()),
                             nullptr,
                             &totalBytes,
                             &freeBytes)) {
        snapshot.storagePercent =
            Reading::unavailable(QStringLiteral("GetDiskFreeSpaceEx failed for %1").arg(root));
        return;
    }

    const quint64 used = totalBytes.QuadPart >= freeBytes.QuadPart
        ? totalBytes.QuadPart - freeBytes.QuadPart
        : 0;

    snapshot.storageName = QStringLiteral("System volume (%1)").arg(root.left(2));
    snapshot.storageTotalBytes = totalBytes.QuadPart;
    snapshot.storageUsedBytes = used;

    const auto percent = percentage(used, totalBytes.QuadPart);
    if (!percent) {
        snapshot.storagePercent =
            Reading::unavailable(QStringLiteral("System volume reports no capacity"));
        return;
    }
    snapshot.storagePercent = Reading::available(
        *percent,
        QStringLiteral("%1 of %2").arg(formatBytes(used), formatBytes(totalBytes.QuadPart)));
}

void readProcessPressure(MetricsSnapshot &snapshot)
{
    quint64 processCount = 0;
    bool processCountAvailable = false;
    HANDLE processes = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (processes != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        if (Process32FirstW(processes, &entry)) {
            do {
                if (entry.th32ProcessID != 0) {
                    ++processCount;
                }
            } while (Process32NextW(processes, &entry));
            processCountAvailable = true;
        }
        CloseHandle(processes);
    }

    quint32 cpus = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (cpus == 0) {
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        cpus = info.dwNumberOfProcessors;
    }
    cpus = qMax<quint32>(1, cpus);

    snapshot.logicalCpus = cpus;
    snapshot.processCount = processCountAvailable ? processCount : 0;

    bool queueAvailable = false;
    double queueLength = 0.0;
    PDH_HQUERY query = nullptr;
    PDH_HCOUNTER counter = nullptr;
    if (PdhOpenQueryW(nullptr, 0, &query) == ERROR_SUCCESS) {
        PDH_STATUS status = PdhAddEnglishCounterW(
            query, L"\\System\\Processor Queue Length", 0, &counter);
        if (status != ERROR_SUCCESS) {
            status = PdhAddCounterW(
                query, L"\\System\\Processor Queue Length", 0, &counter);
        }
        if (status == ERROR_SUCCESS && PdhCollectQueryData(query) == ERROR_SUCCESS) {
            PDH_FMT_COUNTERVALUE value{};
            if (PdhGetFormattedCounterValue(counter, PDH_FMT_DOUBLE, nullptr, &value)
                    == ERROR_SUCCESS
                && value.CStatus == PDH_CSTATUS_VALID_DATA) {
                queueLength = value.doubleValue;
                queueAvailable = true;
            }
        }
        PdhCloseQuery(query);
    }

    if (!queueAvailable) {
        snapshot.processPressure = Reading::unavailable(
            processCountAvailable
                ? QStringLiteral("Processor queue counter unavailable · %1 processes")
                      .arg(processCount)
                : QStringLiteral("Processor queue counter unavailable"));
        return;
    }

    snapshot.runnableCount = static_cast<quint64>(qMax(0.0, queueLength));
    QString detail = QStringLiteral("%1 queued threads / %2 CPUs")
                         .arg(qRound64(queueLength))
                         .arg(cpus);
    if (processCountAvailable) {
        detail += QStringLiteral(" · %1 processes").arg(processCount);
    }
    snapshot.processPressure = Reading::available(
        queueLength / static_cast<double>(cpus), detail);
}

void readProcesses(PlatformState &state, MetricsSnapshot &snapshot)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        return;
    }
    const qint64 wallMs = steadyMs();
    const double cpuDivisor = qMax(1, QThread::idealThreadCount());
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snap, &entry)) {
        do {
            if (entry.th32ProcessID == 0) {
                continue;
            }
            ProcessInfo info;
            info.pid = entry.th32ProcessID;
            info.ppid = entry.th32ParentProcessID;
            info.name = QString::fromWCharArray(entry.szExeFile);
            info.threads = static_cast<int>(entry.cntThreads);
            HANDLE process = OpenProcess(
                PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
            if (process) {
                FILETIME creation{};
                FILETIME exitTime{};
                FILETIME kernel{};
                FILETIME user{};
                PROCESS_MEMORY_COUNTERS counters{};
                if (GetProcessTimes(process, &creation, &exitTime, &kernel, &user)
                    && GetProcessMemoryInfo(process, &counters, sizeof(counters))) {
                    info.startToken = fileTimeValue(creation);
                    info.startWallMs = static_cast<qint64>(info.startToken / 10000ULL - 11644473600000ULL);
                    info.rssBytes = counters.WorkingSetSize;
                    info.cpuTimeMs =
                        (fileTimeValue(kernel) + fileTimeValue(user)) / 10000ULL;
                    if (const auto percent = state.cpuTracker.update(
                            info.pid,
                            info.startToken,
                            (fileTimeValue(kernel) + fileTimeValue(user)) / 10000ULL,
                            wallMs)) {
                        info.cpuPercent = *percent / cpuDivisor;
                    }
                }
                CloseHandle(process);
            }
            snapshot.processes.append(info);
        } while (Process32NextW(snap, &entry));
    }
    CloseHandle(snap);
}

void readFrequency(PlatformState &state, MetricsSnapshot &snapshot)
{
    if (!state.pdhFreqQuery || !state.pdhFreqCounter) {
        HQUERY query = nullptr;
        HCOUNTER counter = nullptr;
        if (PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS || !query
            || PdhAddEnglishCounterW(query,
                                      L"\\Processor Information(*)\\Processor Frequency",
                                      0,
                                      &counter)
                    != ERROR_SUCCESS
            || !counter) {
            if (query) {
                PdhCloseQuery(query);
            }
            const QString reason = QStringLiteral("Frequency counter unavailable");
            snapshot.frequency.averageMHz = Reading::unavailable(reason);
            snapshot.frequency.maxMHz = Reading::unavailable(reason);
            return;
        }
        state.pdhFreqQuery = query;
        state.pdhFreqCounter = counter;
    }
    if (PdhCollectQueryData(static_cast<HQUERY>(state.pdhFreqQuery)) != ERROR_SUCCESS) {
        const QString reason = QStringLiteral("Frequency sample failed");
        snapshot.frequency.averageMHz = Reading::unavailable(reason);
        snapshot.frequency.maxMHz = Reading::unavailable(reason);
        return;
    }
    if (!state.pdhFreqPrimed) {
        state.pdhFreqPrimed = true;
        const Reading pending = Reading::pending(QStringLiteral("Collecting first frequency sample"));
        snapshot.frequency.averageMHz = pending;
        snapshot.frequency.maxMHz = pending;
        return;
    }
    DWORD bufferSize = 0;
    DWORD itemCount = 0;
    PdhGetFormattedCounterArrayW(static_cast<HCOUNTER>(state.pdhFreqCounter),
                                 PDH_FMT_DOUBLE,
                                 &bufferSize,
                                 &itemCount,
                                 nullptr);
    if (bufferSize == 0) {
        const QString reason = QStringLiteral("Frequency read failed");
        snapshot.frequency.averageMHz = Reading::unavailable(reason);
        snapshot.frequency.maxMHz = Reading::unavailable(reason);
        return;
    }
    std::vector<BYTE> buffer(bufferSize);
    if (PdhGetFormattedCounterArrayW(static_cast<HCOUNTER>(state.pdhFreqCounter),
                                     PDH_FMT_DOUBLE,
                                     &bufferSize,
                                     &itemCount,
                                     reinterpret_cast<PPDH_FMT_COUNTERVALUE_ITEM_W>(buffer.data()))
        != ERROR_SUCCESS) {
        const QString reason = QStringLiteral("Frequency read failed");
        snapshot.frequency.averageMHz = Reading::unavailable(reason);
        snapshot.frequency.maxMHz = Reading::unavailable(reason);
        return;
    }
    double total = 0.0;
    double maxMhz = 0.0;
    quint64 cores = 0;
    const auto *items = reinterpret_cast<const PDH_FMT_COUNTERVALUE_ITEM_W *>(buffer.data());
    for (DWORD i = 0; i < itemCount; ++i) {
        if (items[i].FmtValue.CStatus != ERROR_SUCCESS) {
            continue;
        }
        // Aggregate instances (_Total plus one per NUMA node, case varies).
        if (QString::fromWCharArray(items[i].szName).contains(QStringLiteral("_total"),
                                                              Qt::CaseInsensitive)) {
            continue;
        }
        total += items[i].FmtValue.doubleValue;
        maxMhz = qMax(maxMhz, items[i].FmtValue.doubleValue);
        ++cores;
    }
    if (cores == 0) {
        const QString reason = QStringLiteral("No processor instances");
        snapshot.frequency.averageMHz = Reading::unavailable(reason);
        snapshot.frequency.maxMHz = Reading::unavailable(reason);
        return;
    }
    snapshot.frequency.coresSampled = cores;
    snapshot.frequency.averageMHz = Reading::available(
        total / cores, QStringLiteral("%1 logical processors").arg(cores));
    snapshot.frequency.maxMHz = Reading::available(maxMhz, QStringLiteral("Fastest core"));
}

// Battery flow via WMI BatteryStatus (root\wmi): ChargeRate/DischargeRate in
// milliwatts. Sign convention matches macOS Amperage: positive charges.
Reading readBatteryFlowReading(PlatformState &state, bool onAcLine)
{
    auto *slot = reinterpret_cast<IWbemServices **>(&state.winWbemServices);
    if (!state.winWbemTried) {
        state.winWbemTried = true;
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE) {
            IWbemLocator *locator = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER,
                                           IID_IWbemLocator,
                                           reinterpret_cast<void **>(&locator)))
                && locator != nullptr) {
                IWbemServices *services = nullptr;
                BSTR ns = SysAllocString(L"ROOT\\WMI");
                const HRESULT connected = locator->ConnectServer(ns, nullptr, nullptr, nullptr, 0,
                                                                 nullptr, nullptr, &services);
                SysFreeString(ns);
                if (SUCCEEDED(connected) && services != nullptr) {
                    CoSetProxyBlanket(services, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                                      RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE,
                                      nullptr, EOAC_NONE);
                    *slot = services;
                }
                locator->Release();
            }
        }
    }
    IWbemServices *services = *slot;
    if (services == nullptr) {
        return Reading::unavailable(QStringLiteral("Battery WMI unavailable"));
    }
    IEnumWbemClassObject *enumerator = nullptr;
    BSTR language = SysAllocString(L"WQL");
    BSTR query = SysAllocString(L"SELECT ChargeRate, DischargeRate FROM BatteryStatus");
    const HRESULT hr = services->ExecQuery(
        language, query, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr,
        &enumerator);
    SysFreeString(language);
    SysFreeString(query);
    if (FAILED(hr) || enumerator == nullptr) {
        return Reading::unavailable(QStringLiteral("Battery flow query failed"));
    }
    Reading result = Reading::unavailable(QStringLiteral("Battery flow not reported"));
    ULONG returned = 0;
    IWbemClassObject *obj = nullptr;
    if (SUCCEEDED(enumerator->Next(WBEM_INFINITE, 1, &obj, &returned)) && returned == 1
        && obj != nullptr) {
        const auto readLong = [&obj](const wchar_t *name, long &value) {
            VARIANT v;
            VariantInit(&v);
            if (FAILED(obj->Get(name, 0, &v, 0, 0))) {
                VariantClear(&v);
                return false;
            }
            bool ok = false;
            if (v.vt == VT_I4) {
                value = v.lVal;
                ok = true;
            } else if (v.vt == VT_UI4) {
                value = static_cast<long>(v.ulVal);
                ok = true;
            } else if (v.vt == VT_I2) {
                value = v.iVal;
                ok = true;
            } else if (v.vt == VT_UI2) {
                value = v.uiVal;
                ok = true;
            }
            VariantClear(&v);
            return ok;
        };
        long chargeRate = 0;
        long dischargeRate = 0;
        const bool haveCharge = readLong(L"ChargeRate", chargeRate);
        const bool haveDischarge = readLong(L"DischargeRate", dischargeRate);
        if (haveCharge || haveDischarge) {
            const long long milliwatts =
                onAcLine ? static_cast<long long>(chargeRate)
                         : -static_cast<long long>(dischargeRate);
            const double watts = static_cast<double>(milliwatts) / 1000.0;
            result = (watts < -250.0 || watts > 250.0)
                ? Reading::unavailable(QStringLiteral("Battery flow implausible"))
                : Reading::available(watts,
                                     QStringLiteral("%1 mW (positive charges)").arg(milliwatts));
        }
        obj->Release();
    }
    enumerator->Release();
    return result;
}

void readBattery(PlatformState &state, MetricsSnapshot &snapshot)
{
    SYSTEM_POWER_STATUS status{};
    if (!GetSystemPowerStatus(&status)) {
        snapshot.power.batteryPercent =
            Reading::unavailable(QStringLiteral("Battery status unavailable"));
        snapshot.power.batteryFlowW =
            Reading::unavailable(QStringLiteral("Battery status unavailable"));
        return;
    }
    if (status.BatteryFlag == 128 || status.BatteryFlag == 255) {
        snapshot.power.batteryPercent = Reading::unavailable(QStringLiteral("No battery"));
        snapshot.power.batteryFlowW = Reading::unavailable(QStringLiteral("No battery"));
        snapshot.power.batteryState = QStringLiteral("No battery");
        return;
    }
    if (status.BatteryFlag & 8) {
        snapshot.power.batteryState = QStringLiteral("Charging");
    } else if (status.ACLineStatus == 1) {
        snapshot.power.batteryState = QStringLiteral("AC Power");
    } else if (status.ACLineStatus == 0) {
        snapshot.power.batteryState = QStringLiteral("On battery");
    }
    snapshot.power.batteryFlowW = readBatteryFlowReading(state, status.ACLineStatus == 1);
    if (status.BatteryLifePercent > 100) {
        snapshot.power.batteryPercent =
            Reading::unavailable(QStringLiteral("Battery level unknown"));
        return;
    }
    snapshot.power.batteryPercent = Reading::available(
        status.BatteryLifePercent,
        snapshot.power.batteryState.isEmpty() ? QStringLiteral("Battery")
                                              : snapshot.power.batteryState);
}

QString winTcpStateName(DWORD state)
{
    switch (state) {
    case MIB_TCP_STATE_CLOSED:
        return QStringLiteral("CLOSED");
    case MIB_TCP_STATE_LISTEN:
        return QStringLiteral("LISTEN");
    case MIB_TCP_STATE_SYN_SENT:
        return QStringLiteral("SYN_SENT");
    case MIB_TCP_STATE_SYN_RCVD:
        return QStringLiteral("SYN_RECEIVED");
    case MIB_TCP_STATE_ESTAB:
        return QStringLiteral("ESTABLISHED");
    case MIB_TCP_STATE_FIN_WAIT1:
        return QStringLiteral("FIN_WAIT1");
    case MIB_TCP_STATE_FIN_WAIT2:
        return QStringLiteral("FIN_WAIT2");
    case MIB_TCP_STATE_CLOSE_WAIT:
        return QStringLiteral("CLOSE_WAIT");
    case MIB_TCP_STATE_CLOSING:
        return QStringLiteral("CLOSING");
    case MIB_TCP_STATE_LAST_ACK:
        return QStringLiteral("LAST_ACK");
    case MIB_TCP_STATE_TIME_WAIT:
        return QStringLiteral("TIME_WAIT");
    case MIB_TCP_STATE_DELETE_TCB:
        return QStringLiteral("DELETE_TCB");
    default:
        return QStringLiteral("UNKNOWN");
    }
}

QString querySessionString(DWORD sessionId, WTS_INFO_CLASS infoClass)
{
    LPWSTR buffer = nullptr;
    DWORD bytes = 0;
    QString value;
    if (WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE,
                                    sessionId,
                                    infoClass,
                                    &buffer,
                                    &bytes)
        && buffer != nullptr) {
        value = QString::fromWCharArray(buffer);
    }
    if (buffer != nullptr) {
        WTSFreeMemory(buffer);
    }
    return value;
}

qint64 querySessionLogonMs(DWORD sessionId)
{
    // Note: the WTSLogonTime info class fails with ERROR_NOT_SUPPORTED on
    // current Windows; the session info extension carries the logon time.
    LPWSTR buffer = nullptr;
    DWORD bytes = 0;
    qint64 result = 0;
    if (WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE,
                                    sessionId,
                                    WTSSessionInfoEx,
                                    &buffer,
                                    &bytes)
        && buffer != nullptr && bytes >= sizeof(WTSINFOEXW)) {
        const auto *info = reinterpret_cast<WTSINFOEXW *>(buffer);
        if (info->Level == 1) {
            const LONGLONG ft = info->Data.WTSInfoExLevel1.LogonTime.QuadPart;
            if (ft > 0) {
                const quint64 value = static_cast<quint64>(ft);
                if (value >= 116444736000000000ULL) {
                    result = static_cast<qint64>(value / 10000ULL - 11644473600000ULL);
                }
            }
        }
    }
    if (buffer != nullptr) {
        WTSFreeMemory(buffer);
    }
    return result;
}

int querySessionProtocol(DWORD sessionId)
{
    LPWSTR buffer = nullptr;
    DWORD bytes = 0;
    int result = -1;
    if (WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE,
                                    sessionId,
                                    WTSClientProtocolType,
                                    &buffer,
                                    &bytes)
        && buffer != nullptr && bytes >= sizeof(USHORT)) {
        result = *reinterpret_cast<USHORT *>(buffer);
    }
    if (buffer != nullptr) {
        WTSFreeMemory(buffer);
    }
    return result;
}

QString wtsStateName(WTS_CONNECTSTATE_CLASS state)
{
    switch (state) {
    case WTSActive:
        return QStringLiteral("Active");
    case WTSConnected:
        return QStringLiteral("Connected");
    case WTSConnectQuery:
        return QStringLiteral("Connect query");
    case WTSShadow:
        return QStringLiteral("Shadow");
    case WTSDisconnected:
        return QStringLiteral("Disconnected");
    case WTSIdle:
        return QStringLiteral("Idle");
    case WTSListen:
        return QStringLiteral("Listen");
    case WTSReset:
        return QStringLiteral("Reset");
    case WTSDown:
        return QStringLiteral("Down");
    case WTSInit:
        return QStringLiteral("Init");
    default:
        return QStringLiteral("Unknown");
    }
}

QString protocolTypeName(int protocol)
{
    switch (protocol) {
    case 0:
        return QStringLiteral("Console");
    case 1:
        return QStringLiteral("Remote (ICA)");
    case 2:
        return QStringLiteral("Remote Desktop");
    case -1:
        return QStringLiteral("Unknown");
    default:
        return QStringLiteral("Remote");
    }
}

void readSessions(MetricsSnapshot &snapshot)
{
    WTS_SESSION_INFOW *infos = nullptr;
    DWORD count = 0;
    if (!WTSEnumerateSessionsW(WTS_CURRENT_SERVER_HANDLE, 0, 1, &infos, &count)) {
        snapshot.sessionsError = QStringLiteral("Could not enumerate sessions (WTS error %1)")
                                     .arg(GetLastError());
        return;
    }
    for (DWORD i = 0; i < count; ++i) {
        const QString user = querySessionString(infos[i].SessionId, WTSUserName);
        if (user.isEmpty()) {
            continue; // listener and tear-down pseudo-sessions name no user
        }
        SessionInfo session;
        session.user = user;
        session.sessionName = infos[i].pWinStationName != nullptr
            ? QString::fromWCharArray(infos[i].pWinStationName)
            : QString();
        session.state = wtsStateName(infos[i].State);
        session.domain = querySessionString(infos[i].SessionId, WTSDomainName);
        session.loginWallMs = querySessionLogonMs(infos[i].SessionId);
        session.sessionType = protocolTypeName(querySessionProtocol(infos[i].SessionId));
        snapshot.sessions.append(session);
    }
    WTSFreeMemory(infos);
}

QVector<UserInfo> enumerateUsersWin(QString &error)
{
    QVector<UserInfo> out;
    DWORD resume = 0;
    NET_API_STATUS status = NERR_Success;
    do {
        LPBYTE buffer = nullptr;
        DWORD read = 0;
        DWORD total = 0;
        // Note: the SDK declares this Unicode-only API undecorated; there
        // is no NetUserEnumW identifier.
        status = NetUserEnum(nullptr,
                             2,
                             FILTER_NORMAL_ACCOUNT,
                             &buffer,
                             MAX_PREFERRED_LENGTH,
                             &read,
                             &total,
                             &resume);
        if (status != NERR_Success && status != ERROR_MORE_DATA) {
            if (buffer != nullptr) {
                NetApiBufferFree(buffer);
            }
            error = status == ERROR_ACCESS_DENIED
                ? QStringLiteral("Access denied listing local accounts")
                : QStringLiteral("Could not list local accounts (error %1)").arg(status);
            return out;
        }
        const auto *users = reinterpret_cast<USER_INFO_2 *>(buffer);
        for (DWORD i = 0; i < read; ++i) {
            UserInfo info;
            info.name = QString::fromWCharArray(users[i].usri2_name);
            if (users[i].usri2_full_name != nullptr) {
                info.fullName = QString::fromWCharArray(users[i].usri2_full_name);
            }
            switch (users[i].usri2_priv) {
            case USER_PRIV_ADMIN:
                info.idText = QStringLiteral("Administrator");
                info.idSort = 2;
                break;
            case USER_PRIV_USER:
                info.idText = QStringLiteral("User");
                info.idSort = 1;
                break;
            case USER_PRIV_GUEST:
                info.idText = QStringLiteral("Guest");
                info.idSort = 0;
                break;
            default:
                info.idText = QStringLiteral("Unknown");
                info.idSort = -1;
                break;
            }
            const bool disabled = (users[i].usri2_flags & UF_ACCOUNTDISABLE) != 0;
            info.status = disabled ? QStringLiteral("Disabled") : QStringLiteral("Enabled");
            info.statusRank = disabled ? 0 : 1;
            if (users[i].usri2_last_logon > 0) {
                info.lastLogonWallMs =
                    static_cast<qint64>(users[i].usri2_last_logon) * 1000;
            }
            if (users[i].usri2_comment != nullptr) {
                info.detail = QString::fromWCharArray(users[i].usri2_comment);
            }
            out.append(info);
        }
        NetApiBufferFree(buffer);
    } while (status == ERROR_MORE_DATA);
    return out;
}

struct WinServiceConfig
{
    int startType = -1;
    bool delayed = false;
    QString account;
    bool queried = false;
};

WinServiceConfig queryServiceConfig(SC_HANDLE manager, LPCWSTR name)
{
    WinServiceConfig config;
    SC_HANDLE service =
        OpenServiceW(manager, name, SERVICE_QUERY_CONFIG | SERVICE_QUERY_STATUS);
    if (!service) {
        return config;
    }
    DWORD needed = 0;
    QueryServiceConfigW(service, nullptr, 0, &needed);
    if (needed > 0) {
        std::vector<BYTE> buffer(needed);
        auto *cfg = reinterpret_cast<QUERY_SERVICE_CONFIGW *>(buffer.data());
        DWORD actual = 0;
        if (QueryServiceConfigW(service, cfg, needed, &actual)) {
            config.startType = static_cast<int>(cfg->dwStartType);
            if (cfg->lpServiceStartName) {
                config.account = QString::fromWCharArray(cfg->lpServiceStartName);
            }
            config.queried = true;
        }
    }
    SERVICE_DELAYED_AUTO_START_INFO delayed{};
    DWORD bytes = 0;
    if (QueryServiceConfig2W(service,
                             SERVICE_CONFIG_DELAYED_AUTO_START_INFO,
                             reinterpret_cast<LPBYTE>(&delayed),
                             sizeof(delayed),
                             &bytes)) {
        config.delayed = delayed.fDelayedAutostart != FALSE;
    }
    CloseServiceHandle(service);
    return config;
}

QString regString(HKEY key, LPCWSTR valueName)
{
    DWORD type = 0;
    DWORD size = 0;
    if (RegQueryValueExW(key, valueName, nullptr, &type, nullptr, &size) != ERROR_SUCCESS
        || (type != REG_SZ && type != REG_EXPAND_SZ) || size == 0) {
        return {};
    }
    std::vector<wchar_t> buffer(size / sizeof(wchar_t) + 1, L'\0');
    DWORD actual = static_cast<DWORD>(buffer.size() * sizeof(wchar_t));
    if (RegQueryValueExW(key,
                         valueName,
                         nullptr,
                         nullptr,
                         reinterpret_cast<LPBYTE>(buffer.data()),
                         &actual)
        != ERROR_SUCCESS) {
        return {};
    }
    return QString::fromWCharArray(buffer.data()).trimmed();
}

bool regDword(HKEY key, LPCWSTR valueName, DWORD &value)
{
    DWORD type = 0;
    DWORD data = 0;
    DWORD size = sizeof(data);
    if (RegQueryValueExW(key,
                         valueName,
                         nullptr,
                         &type,
                         reinterpret_cast<LPBYTE>(&data),
                         &size)
            != ERROR_SUCCESS
        || type != REG_DWORD) {
        return false;
    }
    value = data;
    return true;
}

void readUninstallKey(HKEY root,
                        LPCWSTR subkey,
                        REGSAM view,
                        QVector<InstalledApp> &out,
                        QSet<QString> &seen)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_READ | view, &key) != ERROR_SUCCESS) {
        return;
    }
    DWORD index = 0;
    wchar_t name[256];
    while (true) {
        DWORD nameLen = 256;
        if (RegEnumKeyExW(key, index, name, &nameLen, nullptr, nullptr, nullptr, nullptr)
            != ERROR_SUCCESS) {
            break;
        }
        ++index;
        HKEY sub = nullptr;
        if (RegOpenKeyExW(key, name, 0, KEY_READ | view, &sub) != ERROR_SUCCESS) {
            continue;
        }
        // Mirror the Settings app: skip nameless keys, hidden system
        // components, and child patch entries.
        const QString displayName = regString(sub, L"DisplayName");
        DWORD systemComponent = 0;
        regDword(sub, L"SystemComponent", systemComponent);
        const QString parentKey = regString(sub, L"ParentKeyName");
        if (!displayName.isEmpty() && systemComponent == 0 && parentKey.isEmpty()) {
            InstalledApp app;
            app.name = displayName;
            app.version = regString(sub, L"DisplayVersion");
            app.publisher = regString(sub, L"Publisher");
            // Registry views overlap (the HKCU 32-bit view mirrors the
            // 64-bit one): collapse exact duplicates, keep first occurrence.
            const QString fingerprint =
                app.name.toLower() + QLatin1Char('\n') + app.version.toLower()
                + QLatin1Char('\n') + app.publisher.toLower();
            if (seen.contains(fingerprint)) {
                RegCloseKey(sub);
                continue;
            }
            seen.insert(fingerprint);
            DWORD estimatedKb = 0;
            if (regDword(sub, L"EstimatedSize", estimatedKb)) {
                app.sizeBytes = static_cast<quint64>(estimatedKb) * 1024ULL;
                app.sizeKnown = true;
            }
            app.installDate = formatInstallDate(regString(sub, L"InstallDate"));
            app.location = regString(sub, L"InstallLocation");
            const QString uninstall = regString(sub, L"UninstallString");
            app.canUninstall = !uninstall.isEmpty();
            if (app.canUninstall) {
                app.uninstallToken = QStringLiteral("win:") + uninstall;
            }
            out.append(app);
        }
        RegCloseKey(sub);
    }
    RegCloseKey(key);
}

void readConnections(MetricsSnapshot &snapshot)
{
    QVector<ConnectionInfo> out;
    DWORD size = 0;
    GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0);
    if (size > 0) {
        std::vector<BYTE> buffer(size);
        auto *table = reinterpret_cast<PMIB_TCPTABLE_OWNER_PID>(buffer.data());
        if (GetExtendedTcpTable(table, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0)
            == NO_ERROR) {
            for (DWORD i = 0; i < table->dwNumEntries; ++i) {
                const auto &row = table->table[i];
                ConnectionInfo info;
                info.protocol = QStringLiteral("TCP");
                info.localAddress = formatIpv4AddressFromWire(row.dwLocalAddr);
                info.localPort = ntohs(static_cast<u_short>(row.dwLocalPort));
                if (row.dwRemoteAddr != 0 || row.dwRemotePort != 0) {
                    info.remoteAddress = formatIpv4AddressFromWire(row.dwRemoteAddr);
                    info.remotePort = ntohs(static_cast<u_short>(row.dwRemotePort));
                }
                info.state = winTcpStateName(row.dwState);
                info.pid = row.dwOwningPid;
                out.append(info);
            }
        }
    }
    size = 0;
    GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET6, TCP_TABLE_OWNER_PID_ALL, 0);
    if (size > 0) {
        std::vector<BYTE> buffer(size);
        auto *table = reinterpret_cast<PMIB_TCP6TABLE_OWNER_PID>(buffer.data());
        if (GetExtendedTcpTable(table, &size, FALSE, AF_INET6, TCP_TABLE_OWNER_PID_ALL, 0)
            == NO_ERROR) {
            for (DWORD i = 0; i < table->dwNumEntries; ++i) {
                const auto &row = table->table[i];
                ConnectionInfo info;
                info.protocol = QStringLiteral("TCP");
                info.localAddress = formatIpv6Address(
                    QByteArray(reinterpret_cast<const char *>(row.ucLocalAddr), 16));
                if (row.dwLocalScopeId != 0) {
                    info.localAddress += QStringLiteral("%1").arg(row.dwLocalScopeId);
                }
                info.localPort = ntohs(static_cast<u_short>(row.dwLocalPort));
                info.state = winTcpStateName(row.dwState);
                info.pid = row.dwOwningPid;
                out.append(info);
            }
        }
    }
    size = 0;
    GetExtendedUdpTable(nullptr, &size, FALSE, AF_INET, UDP_TABLE_OWNER_PID, 0);
    if (size > 0) {
        std::vector<BYTE> buffer(size);
        auto *table = reinterpret_cast<PMIB_UDPTABLE_OWNER_PID>(buffer.data());
        if (GetExtendedUdpTable(table, &size, FALSE, AF_INET, UDP_TABLE_OWNER_PID, 0) == NO_ERROR) {
            for (DWORD i = 0; i < table->dwNumEntries; ++i) {
                const auto &row = table->table[i];
                ConnectionInfo info;
                info.protocol = QStringLiteral("UDP");
                info.localAddress = formatIpv4AddressFromWire(row.dwLocalAddr);
                info.localPort = ntohs(static_cast<u_short>(row.dwLocalPort));
                info.pid = row.dwOwningPid;
                out.append(info);
            }
        }
    }
    size = 0;
    GetExtendedUdpTable(nullptr, &size, FALSE, AF_INET6, UDP_TABLE_OWNER_PID, 0);
    if (size > 0) {
        std::vector<BYTE> buffer(size);
        auto *table = reinterpret_cast<PMIB_UDP6TABLE_OWNER_PID>(buffer.data());
        if (GetExtendedUdpTable(table, &size, FALSE, AF_INET6, UDP_TABLE_OWNER_PID, 0) == NO_ERROR) {
            for (DWORD i = 0; i < table->dwNumEntries; ++i) {
                const auto &row = table->table[i];
                ConnectionInfo info;
                info.protocol = QStringLiteral("UDP");
                info.localAddress = formatIpv6Address(
                    QByteArray(reinterpret_cast<const char *>(row.ucLocalAddr), 16));
                if (row.dwLocalScopeId != 0) {
                    info.localAddress += QStringLiteral("%1").arg(row.dwLocalScopeId);
                }
                info.localPort = ntohs(static_cast<u_short>(row.dwLocalPort));
                info.pid = row.dwOwningPid;
                out.append(info);
            }
        }
    }
    snapshot.connections = out;
}

void readSystemInfo(MetricsSnapshot &snapshot)
{
    WCHAR brand[256] = {};
    DWORD brandSize = sizeof(brand);
    if (RegGetValueW(HKEY_LOCAL_MACHINE,
                     L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                     L"ProcessorNameString",
                     RRF_RT_REG_SZ,
                     nullptr,
                     brand,
                     &brandSize)
        == ERROR_SUCCESS) {
        snapshot.systemInfo.cpu.model = QString::fromWCharArray(brand).trimmed();
    }
    DWORD topologySize = 0;
    GetLogicalProcessorInformation(nullptr, &topologySize);
    if (topologySize > 0) {
        std::vector<BYTE> buffer(topologySize);
        auto *infos = reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION *>(buffer.data());
        DWORD count = 0;
        if (GetLogicalProcessorInformation(infos, &topologySize)) {
            count = topologySize / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION);
        }
        quint32 packages = 0;
        quint32 cores = 0;
        for (DWORD i = 0; i < count; ++i) {
            if (infos[i].Relationship == RelationProcessorPackage) {
                ++packages;
            } else if (infos[i].Relationship == RelationProcessorCore) {
                ++cores;
            }
        }
        const DWORD logical = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
        if (cores > 0) {
            snapshot.systemInfo.cpu.physical = cores;
        }
        if (logical > 0) {
            snapshot.systemInfo.cpu.logical = logical;
        }
        if (packages > 0 && cores > 0 && logical > 0) {
            snapshot.systemInfo.cpu.topology =
                QStringLiteral("%1 package%2 · SMT %3")
                    .arg(packages)
                    .arg(packages == 1 ? QString() : QStringLiteral("s"))
                    .arg(logical > cores ? QStringLiteral("on") : QStringLiteral("off"));
        }
    }
    const quint64 tickMs = GetTickCount64();
    snapshot.uptimeSeconds = tickMs / 1000ULL;
    snapshot.bootWallMs = QDateTime::currentMSecsSinceEpoch() - static_cast<qint64>(tickMs);
    PERFORMANCE_INFORMATION performance{};
    performance.cb = sizeof(performance);
    if (GetPerformanceInfo(&performance, sizeof(performance))
        && performance.CommitLimit > performance.PhysicalTotal) {
        snapshot.systemInfo.swapTotal =
            (performance.CommitLimit - performance.PhysicalTotal) * performance.PageSize;
    }
    IDXGIFactory1 *factory = nullptr;
    if (CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory)) == S_OK
        && factory) {
        for (UINT i = 0;; ++i) {
            IDXGIAdapter1 *adapter = nullptr;
            if (factory->EnumAdapters1(i, &adapter) != S_OK || !adapter) {
                break;
            }
            DXGI_ADAPTER_DESC1 desc{};
            if (adapter->GetDesc1(&desc) == S_OK) {
                const QString name = QString::fromWCharArray(desc.Description).trimmed();
                if (!name.isEmpty()) {
                    GpuInfo gpu;
                    gpu.name = name;
                    gpu.detail = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
                        ? QStringLiteral("Software rasterizer")
                        : QStringLiteral("%1 VRAM").arg(formatBytes(desc.DedicatedVideoMemory));
                    snapshot.systemInfo.gpus.append(gpu);
                }
            }
            adapter->Release();
        }
        factory->Release();
    }
}

void readNetwork(PlatformState &state, MetricsSnapshot &snapshot, double elapsedSeconds)
{
    PMIB_IF_TABLE2 table = nullptr;
    if (GetIfTable2(&table) != NO_ERROR || table == nullptr) {
        const QString reason = QStringLiteral("GetIfTable2 failed");
        snapshot.networkDownPerSecond = Reading::unavailable(reason);
        snapshot.networkUpPerSecond = Reading::unavailable(reason);
        return;
    }

    quint64 receive = 0;
    quint64 transmit = 0;
    for (ULONG index = 0; index < table->NumEntries; ++index) {
        const MIB_IF_ROW2 &row = table->Table[index];
        if (row.Type == IF_TYPE_SOFTWARE_LOOPBACK) {
            continue;
        }
        receive += row.InOctets;
        transmit += row.OutOctets;
    }
    FreeMibTable(table);

    snapshot.networkDownTotalBytes = receive;
    snapshot.networkUpTotalBytes = transmit;

    if (state.hasNetwork) {
        const auto down = counterRate(receive, state.networkReceive, elapsedSeconds);
        const auto up = counterRate(transmit, state.networkTransmit, elapsedSeconds);
        if (down && up) {
            snapshot.networkDownPerSecond = Reading::available(*down);
            snapshot.networkUpPerSecond = Reading::available(*up);
        } else {
            const QString reason = QStringLiteral("Network counters reset or clock did not advance");
            snapshot.networkDownPerSecond = Reading::unavailable(reason);
            snapshot.networkUpPerSecond = Reading::unavailable(reason);
        }
    } else {
        snapshot.networkDownPerSecond =
            Reading::pending(QStringLiteral("Collecting first network delta"));
        snapshot.networkUpPerSecond =
            Reading::pending(QStringLiteral("Collecting first network delta"));
    }

    state.networkReceive = receive;
    state.networkTransmit = transmit;
    state.hasNetwork = true;
}

} // namespace

void readUsers(PlatformState &state, MetricsSnapshot &snapshot)
{
    readSessions(snapshot);
    const qint64 now = steadyMs();
    if (state.usersEnumMs != 0 && now - state.usersEnumMs < 60000) {
        snapshot.users = state.usersCache;
        snapshot.usersError = state.usersErrorCache;
        return;
    }
    QString error;
    state.usersCache = enumerateUsersWin(error);
    state.usersErrorCache = error;
    state.usersEnumMs = now;
    snapshot.users = state.usersCache;
    snapshot.usersError = state.usersErrorCache;
}

void readServices(PlatformState &state, MetricsSnapshot &snapshot)
{
    const qint64 now = steadyMs();
    if (state.servicesEnumMs != 0 && now - state.servicesEnumMs < 5000) {
        snapshot.services = state.servicesCache;
        snapshot.servicesError = state.servicesErrorCache;
        return;
    }
    QVector<ServiceInfo> out;
    QString error;
    SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ENUMERATE_SERVICE);
    if (!manager) {
        error = GetLastError() == ERROR_ACCESS_DENIED
            ? QStringLiteral("Access denied opening the service manager")
            : QStringLiteral("Could not open the service manager (error %1)")
                  .arg(GetLastError());
    } else {
        DWORD needed = 0;
        DWORD returned = 0;
        DWORD resume = 0;
        EnumServicesStatusExW(manager,
                              SC_ENUM_PROCESS_INFO,
                              SERVICE_WIN32,
                              SERVICE_STATE_ALL,
                              nullptr,
                              0,
                              &needed,
                              &returned,
                              &resume,
                              nullptr);
        if (needed == 0) {
            error = QStringLiteral("Could not enumerate services");
        } else {
            std::vector<BYTE> buffer(needed);
            auto *infos = reinterpret_cast<ENUM_SERVICE_STATUS_PROCESSW *>(buffer.data());
            DWORD capacity = needed;
            if (EnumServicesStatusExW(manager,
                                      SC_ENUM_PROCESS_INFO,
                                      SERVICE_WIN32,
                                      SERVICE_STATE_ALL,
                                      buffer.data(),
                                      needed,
                                      &capacity,
                                      &returned,
                                      &resume,
                                      nullptr)) {
                for (DWORD i = 0; i < returned; ++i) {
                    ServiceInfo info;
                    info.name = QString::fromWCharArray(infos[i].lpServiceName);
                    info.displayName = infos[i].lpDisplayName != nullptr
                        ? QString::fromWCharArray(infos[i].lpDisplayName)
                        : info.name;
                    const DWORD current = infos[i].ServiceStatusProcess.dwCurrentState;
                    info.state = winServiceStateName(static_cast<int>(current));
                    info.running = current == SERVICE_RUNNING;
                    info.transitional = current == SERVICE_START_PENDING
                        || current == SERVICE_STOP_PENDING
                        || current == SERVICE_CONTINUE_PENDING
                        || current == SERVICE_PAUSE_PENDING;
                    const WinServiceConfig config =
                        queryServiceConfig(manager, infos[i].lpServiceName);
                    info.startup = config.queried
                        ? winServiceStartupName(config.startType, config.delayed)
                        : QStringLiteral("Unknown");
                    info.detail = config.account;
                    out.append(info);
                }
            } else {
                error = QStringLiteral("Could not enumerate services (error %1)")
                            .arg(GetLastError());
            }
        }
        CloseServiceHandle(manager);
    }
    state.servicesCache = out;
    state.servicesErrorCache = error;
    state.servicesEnumMs = now;
    snapshot.services = out;
    snapshot.servicesError = error;
}

void readInstalledApps(PlatformState &state, MetricsSnapshot &snapshot)
{
    const qint64 now = steadyMs();
    if (state.appsEnumMs != 0 && now - state.appsEnumMs < 60000) {
        snapshot.apps = state.appsCache;
        snapshot.appsError = state.appsErrorCache;
        return;
    }
    QVector<InstalledApp> out;
    QSet<QString> seen;
    constexpr const wchar_t *subkey =
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
    readUninstallKey(HKEY_LOCAL_MACHINE, subkey, 0, out, seen);
    readUninstallKey(HKEY_CURRENT_USER, subkey, 0, out, seen);
#ifdef _WIN64
    readUninstallKey(HKEY_LOCAL_MACHINE, subkey, KEY_WOW64_32KEY, out, seen);
    readUninstallKey(HKEY_CURRENT_USER, subkey, KEY_WOW64_32KEY, out, seen);
#else
    readUninstallKey(HKEY_LOCAL_MACHINE, subkey, KEY_WOW64_64KEY, out, seen);
    readUninstallKey(HKEY_CURRENT_USER, subkey, KEY_WOW64_64KEY, out, seen);
#endif
    state.appsCache = out;
    state.appsErrorCache =
        out.isEmpty() ? QStringLiteral("No installed applications found") : QString();
    state.appsEnumMs = now;
    snapshot.apps = state.appsCache;
    snapshot.appsError = state.appsErrorCache;
}

// Documented only in the Windows DDK, but stable since Windows Vista and the
// only way to obtain per-logical-processor times without a driver.
extern "C" LONG NTAPI NtQuerySystemInformation(ULONG infoClass,
                                               PVOID buffer,
                                               ULONG length,
                                               PULONG returnedLength);

namespace {

constexpr ULONG kSystemProcessorPerformanceInformation = 8;

struct ProcessorPerformanceInformation
{
    LARGE_INTEGER idleTime;
    LARGE_INTEGER kernelTime;
    LARGE_INTEGER userTime;
    LARGE_INTEGER dpcTime;
    LARGE_INTEGER interruptTime;
    ULONG interruptCount;
};

void readCores(PlatformState &state, MetricsSnapshot &snapshot)
{
    constexpr int kCapacity = 1024;
    std::vector<ProcessorPerformanceInformation> buffer(kCapacity);
    ULONG returned = 0;
    const LONG status = NtQuerySystemInformation(
        kSystemProcessorPerformanceInformation,
        buffer.data(),
        static_cast<ULONG>(buffer.size() * sizeof(ProcessorPerformanceInformation)),
        &returned);
    if (status < 0 || returned == 0) {
        snapshot.cores.append(
            CoreLoad{QStringLiteral("CPU"),
                     Reading::unavailable(QStringLiteral("Processor counters unavailable"))});
        return;
    }

    const int count = qMin(kCapacity, static_cast<int>(returned
                                                       / sizeof(ProcessorPerformanceInformation)));
    QVector<PlatformState::WinCoreTimes> current;
    current.reserve(count);
    snapshot.cores.reserve(count);
    for (int index = 0; index < count; ++index) {
        const ProcessorPerformanceInformation &info = buffer[static_cast<size_t>(index)];
        PlatformState::WinCoreTimes times;
        times.idle = static_cast<quint64>(info.idleTime.QuadPart);
        times.kernel = static_cast<quint64>(info.kernelTime.QuadPart);
        times.user = static_cast<quint64>(info.userTime.QuadPart);
        current.append(times);

        const QString label = QStringLiteral("CPU %1").arg(index);
        if (!state.winHasCores || state.winCores.size() != count) {
            snapshot.cores.append(
                CoreLoad{label, Reading::pending(QStringLiteral("Collecting first CPU delta"))});
            continue;
        }
        const PlatformState::WinCoreTimes &previous = state.winCores.at(index);
        if (times.idle < previous.idle || times.kernel < previous.kernel
            || times.user < previous.user) {
            snapshot.cores.append(
                CoreLoad{label, Reading::unavailable(QStringLiteral("Processor counters reset"))});
            continue;
        }
        const quint64 idleDelta = times.idle - previous.idle;
        // KernelTime already includes idle time, matching GetSystemTimes.
        const quint64 totalDelta = (times.kernel - previous.kernel) + (times.user - previous.user);
        const auto percent = totalDelta > 0 && idleDelta <= totalDelta
            ? percentage(totalDelta - idleDelta, totalDelta)
            : std::nullopt;
        snapshot.cores.append(
            CoreLoad{label,
                     percent ? Reading::available(*percent)
                             : Reading::unavailable(QStringLiteral("Core did not advance"))});
    }
    state.winCores = current;
    state.winHasCores = true;
}

// Fills out with one entry per counter instance, or returns false with an empty
// error while the first sample is still being primed.
bool pdhSamples(PlatformState::WinPdhCounter &slot,
                QVector<QPair<QString, double>> &out,
                QString &error)
{
    if (slot.path == nullptr) {
        error = QStringLiteral("No counter configured");
        return false;
    }
    if (slot.query == nullptr || slot.counter == nullptr) {
        HQUERY query = nullptr;
        HCOUNTER counter = nullptr;
        if (PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS || query == nullptr) {
            error = QStringLiteral("Performance counter query unavailable");
            return false;
        }
        if (PdhAddEnglishCounterW(query, slot.path, 0, &counter) != ERROR_SUCCESS
            || counter == nullptr) {
            PdhCloseQuery(query);
            error = QStringLiteral("Counter unavailable: %1").arg(QString::fromWCharArray(slot.path));
            return false;
        }
        slot.query = query;
        slot.counter = counter;
    }
    if (PdhCollectQueryData(static_cast<HQUERY>(slot.query)) != ERROR_SUCCESS) {
        error = QStringLiteral("Could not sample %1").arg(QString::fromWCharArray(slot.path));
        return false;
    }
    if (!slot.primed) {
        slot.primed = true;
        return false;
    }

    DWORD bufferSize = 0;
    DWORD itemCount = 0;
    PdhGetFormattedCounterArrayW(static_cast<HCOUNTER>(slot.counter),
                                 PDH_FMT_DOUBLE,
                                 &bufferSize,
                                 &itemCount,
                                 nullptr);
    if (bufferSize == 0) {
        error = QStringLiteral("Counter returned no instances");
        return false;
    }
    std::vector<BYTE> buffer(bufferSize);
    if (PdhGetFormattedCounterArrayW(
            static_cast<HCOUNTER>(slot.counter),
            PDH_FMT_DOUBLE,
            &bufferSize,
            &itemCount,
            reinterpret_cast<PPDH_FMT_COUNTERVALUE_ITEM_W>(buffer.data()))
        != ERROR_SUCCESS) {
        error = QStringLiteral("Counter read failed");
        return false;
    }
    const auto *items = reinterpret_cast<const PDH_FMT_COUNTERVALUE_ITEM_W *>(buffer.data());
    out.clear();
    for (DWORD index = 0; index < itemCount; ++index) {
        if (items[index].FmtValue.CStatus != ERROR_SUCCESS) {
            continue;
        }
        out.append({QString::fromWCharArray(items[index].szName),
                    items[index].FmtValue.doubleValue});
    }
    return true;
}

bool pdhByteCounter(PlatformState::WinPdhCounter &slot, const wchar_t *path, double &out)
{
    slot.path = path;
    QVector<QPair<QString, double>> samples;
    QString error;
    if (!pdhSamples(slot, samples, error) || samples.isEmpty()) {
        return false;
    }
    out = samples.first().second;
    return true;
}

void readMemoryTaxonomy(PlatformState &state, MetricsSnapshot &snapshot)
{
    // Runs after process enumeration: the compressed bucket reads the Memory
    // Compression working set. Any failure degrades to the old total-only
    // shape (complete stays false); PDH priming makes the first tick one.
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    PERFORMANCE_INFORMATION performance{};
    performance.cb = sizeof(performance);
    double standbyReserve = 0.0;
    double standbyNormal = 0.0;
    double standbyCore = 0.0;
    double modified = 0.0;
    double cache = 0.0;
    double pagefilePct = 0.0;
    // Attempt every counter each sample (no short-circuit): PDH slots prime
    // independently, so chaining with && would stagger readiness over ticks.
    bool pdhOk = true;
    pdhOk = pdhByteCounter(state.winStandbyReserve, L"\\Memory\\Standby Cache Reserve Bytes", standbyReserve) && pdhOk;
    pdhOk = pdhByteCounter(state.winStandbyNormal, L"\\Memory\\Standby Cache Normal Priority Bytes", standbyNormal) && pdhOk;
    pdhOk = pdhByteCounter(state.winStandbyCore, L"\\Memory\\Standby Cache Core Bytes", standbyCore) && pdhOk;
    pdhOk = pdhByteCounter(state.winModifiedList, L"\\Memory\\Modified Page List Bytes", modified) && pdhOk;
    pdhOk = pdhByteCounter(state.winCacheBytes, L"\\Memory\\Cache Bytes", cache) && pdhOk;
    pdhOk = pdhByteCounter(state.winPagefileUsage, L"\\Paging File(_Total)\\% Usage", pagefilePct) && pdhOk;
    // The compression process rejects memory queries, but PDH exposes its
    // working set without a handle. It joins the gate: complete means every
    // bucket below was measured on this tick.
    double compressionWs = 0.0;
    pdhOk = pdhByteCounter(state.winCompressionWs, L"\\Process(Memory Compression)\\Working Set", compressionWs) && pdhOk;
    const bool ok = GlobalMemoryStatusEx(&memory) && GetPerformanceInfo(&performance, sizeof(performance))
        && performance.PageSize > 0 && pdhOk;
    if (!ok) {
        snapshot.memoryTaxonomy = MemoryTaxonomy{};
        snapshot.memoryTaxonomy.totalBytes = snapshot.memoryTotalBytes;
        return;
    }
    const quint64 compressed =
        compressionWs > 0.0 ? static_cast<quint64>(compressionWs) : 0;
    const quint64 pageSize = performance.PageSize;
    WindowsMemoryInput input;
    input.totalPhys = memory.ullTotalPhys;
    input.availPhys = memory.ullAvailPhys;
    input.standbyBytes = static_cast<quint64>(qMax(0.0, standbyReserve + standbyNormal + standbyCore));
    input.modifiedBytes = static_cast<quint64>(qMax(0.0, modified));
    input.cacheBytes = static_cast<quint64>(qMax(0.0, cache));
    input.kernelNonpagedBytes = static_cast<quint64>(performance.KernelNonpaged) * pageSize;
    input.compressedBytes = compressed;
    input.pagefileUsagePct = pagefilePct;
    input.pagefileBytes = memory.ullTotalPageFile > memory.ullTotalPhys
        ? memory.ullTotalPageFile - memory.ullTotalPhys
        : 0;
    snapshot.memoryTaxonomy = computeWindowsMemoryTaxonomy(input);
}

// Engine instances look like
// pid_1234_luid_0x00000000_0x0000C4E3_phys_0_eng_0_engtype_3D, so the LUID part
// identifies the adapter a counter belongs to.
QString gpuAdapterId(const QString &instance)
{
    const int luid = instance.indexOf(QStringLiteral("luid_"));
    if (luid < 0) {
        return QString();
    }
    const int phys = instance.indexOf(QStringLiteral("_phys_"), luid);
    return instance.mid(luid, (phys < 0 ? instance.size() : phys) - luid);
}

void readDiskIo(PlatformState &state, MetricsSnapshot &snapshot)
{
    state.winDiskRead.path = L"\\PhysicalDisk(_Total)\\Disk Read Bytes/sec";
    state.winDiskWrite.path = L"\\PhysicalDisk(_Total)\\Disk Write Bytes/sec";
    QVector<QPair<QString, double>> readSamples;
    QVector<QPair<QString, double>> writeSamples;
    QString error;
    QString writeError;
    const bool readOk = pdhSamples(state.winDiskRead, readSamples, error);
    const bool writeOk = pdhSamples(state.winDiskWrite, writeSamples, writeError);
    const auto sumValues = [](const QVector<QPair<QString, double>> &samples) {
        double total = 0.0;
        for (const auto &sample : samples) {
            total += qMax(0.0, sample.second);
        }
        return total;
    };
    snapshot.diskReadPerSecond =
        !readOk ? (error.isEmpty()
                       ? Reading::pending(QStringLiteral("Collecting first disk sample"))
                       : Reading::unavailable(error))
                : Reading::available(sumValues(readSamples),
                                     QStringLiteral("Physical disk totals"));
    snapshot.diskWritePerSecond =
        !writeOk ? (writeError.isEmpty()
                        ? Reading::pending(QStringLiteral("Collecting first disk sample"))
                        : Reading::unavailable(writeError))
                 : Reading::available(sumValues(writeSamples),
                                      QStringLiteral("Physical disk totals"));
}

void readGpu(PlatformState &state, MetricsSnapshot &snapshot)
{
    // Windows exposes no public GPU clock counter (PDH has utilization and
    // memory only); say so instead of inventing a frequency.
    snapshot.gpu.clockMHz =
        Reading::unavailable(QStringLiteral("GPU clock not exposed by Windows counters"));
    state.winGpuEngine.path = L"\\GPU Engine(*)\\Utilization Percentage";
    QVector<QPair<QString, double>> samples;
    QString error;
    if (!pdhSamples(state.winGpuEngine, samples, error)) {
        snapshot.gpu.utilization = error.isEmpty()
            ? Reading::pending(QStringLiteral("Collecting first GPU sample"))
            : Reading::unavailable(error);
        return;
    }

    QHash<QString, double> perAdapter;
    for (const auto &sample : samples) {
        perAdapter[gpuAdapterId(sample.first)] += qMax(0.0, sample.second);
    }
    if (perAdapter.isEmpty()) {
        snapshot.gpu.utilization =
            Reading::unavailable(QStringLiteral("No GPU engine counters on this system"));
        return;
    }
    double busiest = 0.0;
    for (double value : perAdapter) {
        busiest = qMax(busiest, value);
    }
    // Engines overlap (3D plus copy), so a summed adapter figure is clamped to
    // a percentage of that adapter's capacity.
    snapshot.gpu.utilization = Reading::available(
        qBound(0.0, busiest, 100.0),
        QStringLiteral("Busiest of %1 adapters · engine counters").arg(perAdapter.size()));
}

void readThermal(PlatformState &state, MetricsSnapshot &snapshot)
{
    state.winThermalZone.path = L"\\Thermal Zone Information(*)\\Temperature";
    QVector<QPair<QString, double>> samples;
    QString error;
    if (!pdhSamples(state.winThermalZone, samples, error)) {
        const Reading reading = error.isEmpty()
            ? Reading::pending(QStringLiteral("Collecting first thermal sample"))
            : Reading::unavailable(error);
        snapshot.thermal.cpuDieC = reading;
        return;
    }

    // The counter reports kelvin; keep the hottest zone that looks plausible.
    double hottest = 0.0;
    int zones = 0;
    for (const auto &sample : samples) {
        const double celsius = sample.second - 273.15;
        if (celsius > -40.0 && celsius < 150.0) {
            hottest = zones == 0 ? celsius : qMax(hottest, celsius);
            ++zones;
        }
    }
    if (zones == 0) {
        snapshot.thermal.cpuDieC =
            Reading::unavailable(QStringLiteral("No usable ACPI thermal zone reading"));
        return;
    }
    snapshot.thermal.cpuDieC = Reading::available(
        hottest, QStringLiteral("Hottest of %1 ACPI thermal zones").arg(zones));
}

} // namespace

MetricsSnapshot samplePlatform(PlatformState &state, double elapsedSeconds)
{
    MetricsSnapshot snapshot;

    FILETIME idleTime{};
    FILETIME kernelTime{};
    FILETIME userTime{};
    if (GetSystemTimes(&idleTime, &kernelTime, &userTime)) {
        const quint64 idle = fileTimeValue(idleTime);
        const quint64 kernel = fileTimeValue(kernelTime);
        const quint64 user = fileTimeValue(userTime);

        if (state.hasCpu) {
            if (idle >= state.winIdle && kernel >= state.winKernel && user >= state.winUser) {
                const quint64 idleDelta = idle - state.winIdle;
                const quint64 totalDelta = (kernel - state.winKernel) + (user - state.winUser);
                const auto percent = totalDelta > 0 && idleDelta <= totalDelta
                    ? percentage(totalDelta - idleDelta, totalDelta)
                    : std::nullopt;
                snapshot.cpuPercent = percent
                    ? Reading::available(*percent)
                    : Reading::unavailable(QStringLiteral("CPU counters did not advance"));
            } else {
                snapshot.cpuPercent = Reading::unavailable(QStringLiteral("CPU counters reset"));
            }
        } else {
            snapshot.cpuPercent = Reading::pending(QStringLiteral("Collecting first CPU delta"));
        }

        state.winIdle = idle;
        state.winKernel = kernel;
        state.winUser = user;
        state.hasCpu = true;
    } else {
        snapshot.cpuPercent = Reading::unavailable(QStringLiteral("GetSystemTimes failed"));
    }

    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    if (GlobalMemoryStatusEx(&memory)) {
        const quint64 used = memory.ullTotalPhys >= memory.ullAvailPhys
            ? memory.ullTotalPhys - memory.ullAvailPhys
            : 0;
        snapshot.memoryTotalBytes = memory.ullTotalPhys;
        snapshot.memoryUsedBytes = used;
        const auto percent = percentage(used, memory.ullTotalPhys);
        snapshot.memoryPercent = percent
            ? Reading::available(
                  *percent,
                  QStringLiteral("%1 of %2").arg(formatBytes(used),
                                                 formatBytes(memory.ullTotalPhys)))
            : Reading::unavailable(QStringLiteral("Memory reports no capacity"));
    } else {
        snapshot.memoryPercent = Reading::unavailable(QStringLiteral("GlobalMemoryStatusEx failed"));
    }

    // Full per-bucket taxonomy from documented APIs; degrades to
    // total-only (complete stays false) while PDH primes or on any failure.
    readMemoryTaxonomy(state, snapshot);

    // Pressure index: the tighter of used% and commit charge %. Commit near
    // the limit means allocation failures are imminent even when RAM looks
    // free, so max() names the binding constraint.
    PERFORMANCE_INFORMATION performance{};
    performance.cb = sizeof(performance);
    if (GetPerformanceInfo(&performance, sizeof(performance)) && performance.CommitLimit > 0
        && snapshot.memoryPercent.hasValue()) {
        const double commit =
            100.0 * static_cast<double>(performance.CommitTotal)
            / static_cast<double>(performance.CommitLimit);
        const double index = qMax(commit, snapshot.memoryPercent.value);
        snapshot.pressureLevel = levelForIndex(index);
        snapshot.memoryPressureIndex = Reading::available(
            index,
            QStringLiteral("Commit %1% · used %2%")
                .arg(formatPercent(commit), formatPercent(snapshot.memoryPercent.value)));
    } else if (snapshot.memoryPercent.hasValue()) {
        const double used = snapshot.memoryPercent.value;
        snapshot.pressureLevel = levelForIndex(used);
        snapshot.memoryPressureIndex =
            Reading::available(used, QStringLiteral("Used only (commit unavailable)"));
    } else {
        snapshot.memoryPressureIndex =
            Reading::unavailable(QStringLiteral("Memory and commit data unavailable"));
    }

    markMacOnlyUnavailable(snapshot);

    readStorage(snapshot);
    readProcessPressure(snapshot);
    readNetwork(state, snapshot, elapsedSeconds);
    readProcesses(state, snapshot);
    readCores(state, snapshot);
    readGpu(state, snapshot);
    readThermal(state, snapshot);
    readFrequency(state, snapshot);
    readBattery(state, snapshot);
    readDiskIo(state, snapshot);
    readSystemInfo(snapshot);
    readStartup(state, snapshot);
    readConnections(snapshot);
    readUsers(state, snapshot);
    readServices(state, snapshot);
    readInstalledApps(state, snapshot);

    return snapshot;
}

} // namespace tmog::detail
