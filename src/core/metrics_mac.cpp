#include "core/metrics_internal.h"

#include <QByteArray>
#include <QDateTime>
#include <QDir>
#include <QProcess>
#include <QSettings>
#include <QThread>

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <libproc.h>
#include <mach/mach.h>
#include <mach/mach_host.h>
#include <mach/mach_time.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <net/if.h>
#include <net/route.h>
#include <sys/proc.h>
#include <sys/proc_info.h>
#include <sys/socket.h>
#include <sys/statvfs.h>
#include <sys/sysctl.h>
#include <unistd.h>

namespace tmog::detail {

namespace {

void readProcessPressure(MetricsSnapshot &snapshot)
{
    int cpuCount = 0;
    size_t cpuSize = sizeof(cpuCount);
    if (sysctlbyname("hw.logicalcpu", &cpuCount, &cpuSize, nullptr, 0) != 0
        || cpuCount <= 0) {
        cpuCount = QThread::idealThreadCount();
    }
    const quint32 cpus = static_cast<quint32>(qMax(1, cpuCount));

    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_ALL, 0};
    size_t length = 0;
    if (sysctl(mib, 4, nullptr, &length, nullptr, 0) != 0 || length == 0) {
        snapshot.processPressure =
            Reading::unavailable(QStringLiteral("Cannot enumerate processes"));
        return;
    }

    QByteArray buffer;
    size_t actual = 0;
    bool enumerated = false;
    for (int attempt = 0; attempt < 3; ++attempt) {
        buffer.resize(static_cast<int>(length));
        actual = length;
        if (sysctl(mib, 4, buffer.data(), &actual, nullptr, 0) == 0) {
            enumerated = true;
            break;
        }
        if (errno != ENOMEM) {
            break;
        }
        length += length / 2 + 4096;
    }

    if (!enumerated || actual < sizeof(kinfo_proc)) {
        snapshot.processPressure =
            Reading::unavailable(QStringLiteral("Process enumeration failed"));
        return;
    }

    const auto *processes = reinterpret_cast<const kinfo_proc *>(buffer.constData());
    const quint64 processCount = actual / sizeof(kinfo_proc);
    quint64 runningCount = 0;
    for (quint64 index = 0; index < processCount; ++index) {
        if (processes[index].kp_proc.p_stat == SRUN) {
            ++runningCount;
        }
    }

    snapshot.logicalCpus = cpus;
    snapshot.processCount = processCount;
    snapshot.runnableCount = runningCount;
    snapshot.processPressure = Reading::available(
        static_cast<double>(runningCount) / static_cast<double>(cpus),
        QStringLiteral("%1 running processes / %2 CPUs · %3 processes")
            .arg(runningCount)
            .arg(cpus)
            .arg(processCount));
}

void readStorage(MetricsSnapshot &snapshot)
{
    struct statvfs stats
    {
    };
    if (::statvfs("/", &stats) != 0) {
        snapshot.storagePercent = Reading::unavailable(QStringLiteral("statvfs failed for /"));
        return;
    }

    const quint64 blockSize = stats.f_frsize > 0 ? stats.f_frsize : stats.f_bsize;
    const quint64 total = static_cast<quint64>(stats.f_blocks) * blockSize;
    const quint64 free = static_cast<quint64>(stats.f_bfree) * blockSize;
    const quint64 used = total >= free ? total - free : 0;

    snapshot.storageName = QStringLiteral("Root volume (/)");
    snapshot.storageTotalBytes = total;
    snapshot.storageUsedBytes = used;

    const auto percent = percentage(used, total);
    if (!percent) {
        snapshot.storagePercent = Reading::unavailable(QStringLiteral("Root volume reports no capacity"));
        return;
    }
    snapshot.storagePercent = Reading::available(
        *percent, QStringLiteral("%1 of %2").arg(formatBytes(used), formatBytes(total)));
}

std::optional<NetCounters> readNetworkCounters()
{
    int mib[6] = {CTL_NET, PF_ROUTE, 0, 0, NET_RT_IFLIST2, 0};
    size_t length = 0;
    if (sysctl(mib, 6, nullptr, &length, nullptr, 0) != 0 || length == 0) {
        return std::nullopt;
    }

    QByteArray buffer(static_cast<int>(length), Qt::Uninitialized);
    if (sysctl(mib, 6, buffer.data(), &length, nullptr, 0) != 0) {
        return std::nullopt;
    }

    NetCounters counters;
    int interfaces = 0;
    const char *cursor = buffer.constData();
    const char *end = cursor + length;
    while (cursor + sizeof(if_msghdr) <= end) {
        const auto *header = reinterpret_cast<const if_msghdr *>(cursor);
        if (header->ifm_msglen < sizeof(if_msghdr)) {
            break;
        }
        if (header->ifm_type == RTM_IFINFO2) {
            const auto *info = reinterpret_cast<const if_msghdr2 *>(cursor);
            if (!(info->ifm_flags & IFF_LOOPBACK)) {
                counters.receiveBytes += info->ifm_data.ifi_ibytes;
                counters.transmitBytes += info->ifm_data.ifi_obytes;
                ++interfaces;
            }
        }
        cursor += header->ifm_msglen;
    }

    if (interfaces == 0) {
        return std::nullopt;
    }
    return counters;
}

// --- Apple SMC user-client protocol ---

struct SmcVersion
{
    uint8_t major = 0;
    uint8_t minor = 0;
    uint8_t build = 0;
    uint8_t reserved = 0;
    uint16_t release = 0;
};

struct SmcPLimit
{
    uint16_t version = 0;
    uint16_t length = 0;
    uint32_t cpu = 0;
    uint32_t gpu = 0;
    uint32_t mem = 0;
};

struct SmcKeyInfoData
{
    uint32_t dataSize = 0;
    uint32_t dataType = 0;
    uint8_t attributes = 0;
};

// Layout must match the kernel's 80-byte SMC param struct exactly:
// key@0, vers@4, pLimit@12, keyInfo@28, result@40, status@41, data8@42,
// data32@44, bytes@48. The padding is the compiler's natural alignment, which
// is what the kernel struct has too; the asserts pin both offsets and size.
struct SmcParam
{
    uint32_t key = 0;
    SmcVersion vers;
    SmcPLimit pLimit;
    SmcKeyInfoData keyInfo;
    uint8_t result = 0;
    uint8_t status = 0;
    uint8_t data8 = 0;
    uint32_t data32 = 0;
    uint8_t bytes[32] = {};
};
static_assert(offsetof(SmcParam, pLimit) == 12, "SMC pLimit offset");
static_assert(offsetof(SmcParam, keyInfo) == 28, "SMC keyInfo offset");
static_assert(offsetof(SmcParam, result) == 40, "SMC result offset");
static_assert(offsetof(SmcParam, data32) == 44, "SMC data32 offset");
static_assert(offsetof(SmcParam, bytes) == 48, "SMC bytes offset");
static_assert(sizeof(SmcParam) == 80, "SMC param must match the kernel's 80-byte layout");

constexpr uint8_t kSmcKeyFromIndex = 8;
constexpr uint8_t kSmcGetKeyInfo = 9;
constexpr uint8_t kSmcReadKey = 5;
constexpr int kSmcKernelIndex = 2;

bool smcCall(io_connect_t conn, SmcParam &input, SmcParam &output)
{
    size_t outSize = sizeof(output);
    const kern_return_t kr = IOConnectCallStructMethod(
        conn, kSmcKernelIndex, &input, sizeof(input), &output, &outSize);
    return kr == KERN_SUCCESS && outSize == sizeof(output) && output.result == 0;
}

std::optional<uint32_t> smcKeyAtIndex(io_connect_t conn, uint32_t index)
{
    SmcParam in;
    SmcParam out;
    in.data8 = kSmcKeyFromIndex;
    in.data32 = index;
    if (!smcCall(conn, in, out)) {
        return std::nullopt;
    }
    return out.key;
}

struct SmcKeyMeta
{
    uint32_t size = 0;
    uint32_t type = 0;
};

std::optional<SmcKeyMeta> smcKeyMeta(io_connect_t conn, uint32_t key)
{
    SmcParam in;
    SmcParam out;
    in.key = key;
    in.data8 = kSmcGetKeyInfo;
    if (!smcCall(conn, in, out)) {
        return std::nullopt;
    }
    if (out.keyInfo.dataSize == 0 || out.keyInfo.dataSize > 32) {
        return std::nullopt;
    }
    return SmcKeyMeta{out.keyInfo.dataSize, out.keyInfo.dataType};
}

struct SmcRawValue
{
    QByteArray type;
    QByteArray bytes;
};

std::optional<SmcRawValue> smcReadRaw(io_connect_t conn, uint32_t key)
{
    const auto meta = smcKeyMeta(conn, key);
    if (!meta) {
        return std::nullopt;
    }
    SmcParam in;
    SmcParam out;
    in.key = key;
    in.keyInfo.dataSize = meta->size;
    in.keyInfo.dataType = meta->type;
    in.data8 = kSmcReadKey;
    if (!smcCall(conn, in, out)) {
        return std::nullopt;
    }
    char typeChars[4] = {
        static_cast<char>((meta->type >> 24) & 0xff),
        static_cast<char>((meta->type >> 16) & 0xff),
        static_cast<char>((meta->type >> 8) & 0xff),
        static_cast<char>(meta->type & 0xff),
    };
    SmcRawValue value;
    value.type = QByteArray(typeChars, 4);
    value.bytes = QByteArray(reinterpret_cast<const char *>(out.bytes), meta->size);
    return value;
}

std::optional<double> smcReadFloat(io_connect_t conn, uint32_t key)
{
    const auto raw = smcReadRaw(conn, key);
    if (!raw) {
        return std::nullopt;
    }
    return decodeSmcValue(raw->type, raw->bytes);
}

std::optional<uint32_t> smcReadU32BE(io_connect_t conn, uint32_t key)
{
    const auto raw = smcReadRaw(conn, key);
    if (!raw || raw->bytes.size() < 4) {
        return std::nullopt;
    }
    const auto *b = reinterpret_cast<const uint8_t *>(raw->bytes.constData());
    return (uint32_t(b[0]) << 24) | (uint32_t(b[1]) << 16) | (uint32_t(b[2]) << 8) | b[3];
}

bool smcDomainPresent(const PlatformState &state, SmcDomain domain)
{
    for (const SmcDiscoveredKey &key : state.smcKeys) {
        if (key.domain == domain) {
            return true;
        }
    }
    return false;
}

void smcConsiderKey(PlatformState &state, io_connect_t conn, uint32_t code, bool markIncomplete)
{
    for (const SmcDiscoveredKey &known : state.smcKeys) {
        if (known.code == code) {
            return;
        }
    }
    const QString name = smcKeyName(code);
    if (!name.startsWith(QLatin1Char('T'))) {
        return;
    }
    const auto meta = smcKeyMeta(conn, code);
    if (!meta) {
        if (markIncomplete) {
            const SmcDomain domain = smcDomainForKey(name);
            if (domain == SmcDomain::CpuP || domain == SmcDomain::CpuE
                || domain == SmcDomain::Gpu) {
                state.smcDiscoveryIncomplete = true;
            }
        }
        return;
    }
    char typeChars[4] = {
        static_cast<char>((meta->type >> 24) & 0xff),
        static_cast<char>((meta->type >> 16) & 0xff),
        static_cast<char>((meta->type >> 8) & 0xff),
        static_cast<char>(meta->type & 0xff),
    };
    const auto policy = smcDiscoveryPolicy(name, QByteArray(typeChars, 4), meta->size);
    if (policy == SmcKeyPolicy::Ignore) {
        return;
    }
    if (policy == SmcKeyPolicy::RequirePlausibleValue) {
        const auto value = smcReadFloat(conn, code);
        if (!value || !smcIsPlausibleDiscovery(*value)) {
            return;
        }
    }
    state.smcKeys.append(SmcDiscoveredKey{code, smcDomainForKey(name)});
}

void smcProbeCandidates(PlatformState &state, io_connect_t conn)
{
    // Targeted probes keep first-sweep discovery to tens of milliseconds;
    // absent keys fail fast and are expected, never errors.
    static const char *prefixes[3] = {"Tp", "Te", "Tg"};
    char name[4] = {};
    for (const char *prefix : prefixes) {
        for (int i = 0; i < 64; ++i) {
            name[0] = prefix[0];
            name[1] = prefix[1];
            name[2] = static_cast<char>('0' + i / 10);
            name[3] = static_cast<char>('0' + i % 10);
            smcConsiderKey(state, conn, smcFourCC(name), false);
        }
    }
    static const char *extra[] = {
        "TH00", "TH01", "TH02", "TH03", "TH04", "TH05", "TH06", "TH07", "TH08", "TH09",
        "TH0a", "TH0b", "TH0c", "TH0x", "TB0T", "TB1T", "TB2T", "TB3T", "TB4T", "TB5T",
        "TB6T", "TB7T", "TB8T", "TB9T",
    };
    for (const char *candidate : extra) {
        smcConsiderKey(state, conn, smcFourCC(candidate), false);
    }
}

void smcEnumerateAll(PlatformState &state, io_connect_t conn)
{
    const auto count = smcReadU32BE(conn, smcFourCC("#KEY"));
    if (!count || *count == 0 || *count > 65536) {
        state.smcDiscoveryIncomplete = true;
        return;
    }
    for (uint32_t i = 0; i < *count; ++i) {
        const auto key = smcKeyAtIndex(conn, i);
        if (!key) {
            state.smcDiscoveryIncomplete = true;
            continue;
        }
        smcConsiderKey(state, conn, *key, true);
    }
}

int smcFanCount(io_connect_t conn)
{
    if (const auto count = smcReadFloat(conn, smcFourCC("FNum"))) {
        const int fans = static_cast<int>(*count);
        if (fans > 0) {
            return fans;
        }
    }
    if (const auto maxRpm = smcReadFloat(conn, smcFourCC("F0Mx"))) {
        if (*maxRpm > 0) {
            return 1;
        }
    }
    return 0;
}

// --- CoreFoundation small helpers ---

QString cfString(CFStringRef value)
{
    if (!value) {
        return {};
    }
    char buffer[256];
    if (!CFStringGetCString(value, buffer, sizeof(buffer), kCFStringEncodingUTF8)) {
        return {};
    }
    return QString::fromUtf8(buffer);
}

bool cfInt64(CFTypeRef value, int64_t &out)
{
    if (!value || CFGetTypeID(value) != CFNumberGetTypeID()) {
        return false;
    }
    return CFNumberGetValue(static_cast<CFNumberRef>(value), kCFNumberSInt64Type, &out) == TRUE;
}

// --- IOReport runtime bindings (private SPI, never linked) ---

struct IorFns
{
    using CopyChannelsFn = CFMutableDictionaryRef (*)(CFStringRef, CFStringRef, uint64_t, uint64_t, uint64_t);
    using CreateSubFn = void *(*)(void *, CFMutableDictionaryRef, CFMutableDictionaryRef *, uint64_t, CFTypeRef);
    using CreateSamplesFn = CFDictionaryRef (*)(void *, CFMutableDictionaryRef, CFTypeRef);
    using CreateDeltaFn = CFDictionaryRef (*)(CFDictionaryRef, CFDictionaryRef, CFTypeRef);
    using ChannelStrFn = CFStringRef (*)(CFDictionaryRef);
    using SimpleIntFn = int64_t (*)(CFDictionaryRef, int32_t);
    using FormatFn = int32_t (*)(CFDictionaryRef);
    using StateCountFn = int32_t (*)(CFDictionaryRef);
    using StateNameFn = CFStringRef (*)(CFDictionaryRef, int32_t);
    using StateResidencyFn = int64_t (*)(CFDictionaryRef, int32_t);

    CopyChannelsFn copyChannels = nullptr;
    CreateSubFn createSub = nullptr;
    CreateSamplesFn createSamples = nullptr;
    CreateDeltaFn createDelta = nullptr;
    ChannelStrFn channelName = nullptr;
    ChannelStrFn unitLabel = nullptr;
    ChannelStrFn subGroup = nullptr;
    SimpleIntFn simpleInt = nullptr;
    FormatFn format = nullptr;
    StateCountFn stateCount = nullptr;
    StateNameFn stateName = nullptr;
    StateResidencyFn stateResidency = nullptr;
    bool ready = false;
};

IorFns &iorFns()
{
    static IorFns fns;
    static bool tried = false;
    if (!tried) {
        tried = true;
        fns.copyChannels =
            reinterpret_cast<IorFns::CopyChannelsFn>(dlsym(RTLD_NEXT, "IOReportCopyChannelsInGroup"));
        fns.createSub =
            reinterpret_cast<IorFns::CreateSubFn>(dlsym(RTLD_NEXT, "IOReportCreateSubscription"));
        fns.createSamples =
            reinterpret_cast<IorFns::CreateSamplesFn>(dlsym(RTLD_NEXT, "IOReportCreateSamples"));
        fns.createDelta =
            reinterpret_cast<IorFns::CreateDeltaFn>(dlsym(RTLD_NEXT, "IOReportCreateSamplesDelta"));
        fns.channelName =
            reinterpret_cast<IorFns::ChannelStrFn>(dlsym(RTLD_NEXT, "IOReportChannelGetChannelName"));
        fns.unitLabel =
            reinterpret_cast<IorFns::ChannelStrFn>(dlsym(RTLD_NEXT, "IOReportChannelGetUnitLabel"));
        fns.subGroup =
            reinterpret_cast<IorFns::ChannelStrFn>(dlsym(RTLD_NEXT, "IOReportChannelGetSubGroup"));
        fns.simpleInt =
            reinterpret_cast<IorFns::SimpleIntFn>(dlsym(RTLD_NEXT, "IOReportSimpleGetIntegerValue"));
        fns.format =
            reinterpret_cast<IorFns::FormatFn>(dlsym(RTLD_NEXT, "IOReportChannelGetFormat"));
        fns.stateCount =
            reinterpret_cast<IorFns::StateCountFn>(dlsym(RTLD_NEXT, "IOReportStateGetCount"));
        fns.stateName =
            reinterpret_cast<IorFns::StateNameFn>(dlsym(RTLD_NEXT, "IOReportStateGetNameForIndex"));
        fns.stateResidency =
            reinterpret_cast<IorFns::StateResidencyFn>(dlsym(RTLD_NEXT, "IOReportStateGetResidency"));
        fns.ready = fns.copyChannels && fns.createSub && fns.createSamples && fns.createDelta
            && fns.channelName && fns.unitLabel && fns.subGroup && fns.simpleInt && fns.format
            && fns.stateCount && fns.stateName && fns.stateResidency;
    }
    return fns;
}

bool iorEnsureSub(IorFns &fns,
                  PlatformState::IorSubState &sub,
                  CFStringRef group,
                  CFStringRef subgroup)
{
    if (sub.sub && sub.channels) {
        return true;
    }
    CFMutableDictionaryRef channels = fns.copyChannels(group, subgroup, 0, 0, 0);
    if (!channels) {
        return false;
    }
    CFMutableDictionaryRef subbed = nullptr;
    void *handle = fns.createSub(nullptr, channels, &subbed, 0, nullptr);
    CFRelease(channels);
    if (!handle || !subbed) {
        if (subbed) {
            CFRelease(subbed);
        }
        return false;
    }
    sub.sub = handle;
    sub.channels = subbed;
    return true;
}

// Delta sample between ticks (retained, caller releases). Null on the first
// tick (firstTick set) or on a sampling failure.
CFDictionaryRef iorDelta(IorFns &fns, PlatformState::IorSubState &sub, bool &firstTick)
{
    firstTick = false;
    CFDictionaryRef current =
        fns.createSamples(sub.sub, static_cast<CFMutableDictionaryRef>(sub.channels), nullptr);
    if (!current) {
        return nullptr;
    }
    if (!sub.prev) {
        sub.prev = current;
        firstTick = true;
        return nullptr;
    }
    CFDictionaryRef delta =
        fns.createDelta(static_cast<CFDictionaryRef>(sub.prev), current, nullptr);
    CFRelease(static_cast<CFDictionaryRef>(sub.prev));
    sub.prev = current;
    return delta;
}

struct IorChannelView
{
    CFDictionaryRef dict = nullptr;
    QString name;
    int32_t format = -1;
};

QVector<IorChannelView> iorChannels(IorFns &fns, CFDictionaryRef delta)
{
    QVector<IorChannelView> out;
    CFTypeRef list = CFDictionaryGetValue(delta, CFSTR("IOReportChannels"));
    if (!list || CFGetTypeID(list) != CFArrayGetTypeID()) {
        return out;
    }
    const CFArrayRef array = static_cast<CFArrayRef>(list);
    const CFIndex count = CFArrayGetCount(array);
    for (CFIndex i = 0; i < count; ++i) {
        CFTypeRef item = CFArrayGetValueAtIndex(array, i);
        if (!item || CFGetTypeID(item) != CFDictionaryGetTypeID()) {
            continue;
        }
        IorChannelView view;
        view.dict = static_cast<CFDictionaryRef>(item);
        view.name = cfString(fns.channelName(view.dict));
        view.format = fns.format(view.dict);
        out.append(view);
    }
    return out;
}

double iorJoules(IorFns &fns, CFDictionaryRef channel)
{
    const double raw = static_cast<double>(fns.simpleInt(channel, 0));
    const QString unit = cfString(fns.unitLabel(channel)).toLower();
    if (unit == QStringLiteral("nj")) {
        return raw / 1e9;
    }
    // Both micro-sign spellings; anything else unusual falls to the mJ default.
    if (unit == QStringLiteral("uj") || unit == QStringLiteral("µj")
        || unit == QStringLiteral("μj")) {
        return raw / 1e6;
    }
    if (unit == QStringLiteral("j")) {
        return raw;
    }
    return raw / 1e3;
}

QVector<GpuPState> iorStates(IorFns &fns, CFDictionaryRef channel)
{
    QVector<GpuPState> out;
    const int32_t count = fns.stateCount(channel);
    if (count <= 0 || count > 512) {
        return out;
    }
    for (int32_t i = 0; i < count; ++i) {
        GpuPState state;
        state.name = cfString(fns.stateName(channel, i));
        if (state.name.isEmpty()) {
            state.name = QString::number(i);
        }
        const int64_t ticks = fns.stateResidency(channel, i);
        state.residency = ticks > 0 ? static_cast<quint64>(ticks) : 0;
        out.append(state);
    }
    return out;
}

QByteArray iorReadFreqTable()
{
    io_service_t service =
        IOServiceGetMatchingService(kIOMainPortDefault, IOServiceNameMatching("pmgr"));
    if (service == IO_OBJECT_NULL) {
        return {};
    }
    CFTypeRef prop = IORegistryEntryCreateCFProperty(
        service, CFSTR("voltage-states9"), kCFAllocatorDefault, 0);
    IOObjectRelease(service);
    if (!prop || CFGetTypeID(prop) != CFDataGetTypeID()) {
        if (prop) {
            CFRelease(prop);
        }
        return {};
    }
    const CFDataRef data = static_cast<CFDataRef>(prop);
    QByteArray table(reinterpret_cast<const char *>(CFDataGetBytePtr(data)),
                     static_cast<qsizetype>(CFDataGetLength(data)));
    CFRelease(prop);
    return table;
}

} // namespace

// The SDK stores each endpoint as an in4in6_addr/in6_addr union; both members
// start at offset 0 and are 16 bytes, so the raw bytes are all either shape
// needs. A v4-mapped address keeps the IPv4 address in the last four bytes.
QString socketAddressString(const void *address, bool isV6)
{
    if (isV6) {
        return formatIpv6Address(QByteArray(static_cast<const char *>(address), 16));
    }
    uint32_t v4 = 0;
    std::memcpy(&v4, static_cast<const uint8_t *>(address) + 12, 4);
    return formatIpv4AddressFromWire(v4);
}

void readConnections(MetricsSnapshot &snapshot)
{
    QVector<int> pidBuffer(8192);
    const int pidBytes = proc_listpids(
        PROC_ALL_PIDS, 0, pidBuffer.data(), static_cast<uint32_t>(pidBuffer.size() * 4));
    if (pidBytes <= 0) {
        return;
    }
    const int pidCount = pidBytes / static_cast<int>(sizeof(int));
    QVector<ConnectionInfo> out;
    for (int i = 0; i < pidCount; ++i) {
        const int pid = pidBuffer.at(i);
        if (pid <= 0) {
            continue;
        }
        const int fdSize = proc_pidinfo(pid, PROC_PIDLISTFDS, 0, nullptr, 0);
        if (fdSize <= 0) {
            continue;
        }
        QVector<char> fdBuffer(fdSize);
        const int fdBytes =
            proc_pidinfo(pid, PROC_PIDLISTFDS, 0, fdBuffer.data(), fdBuffer.size());
        if (fdBytes <= 0) {
            continue;
        }
        const int fdCount = fdBytes / static_cast<int>(sizeof(struct proc_fdinfo));
        const auto *fds = reinterpret_cast<const struct proc_fdinfo *>(fdBuffer.constData());
        for (int j = 0; j < fdCount; ++j) {
            if (fds[j].proc_fdtype != PROX_FDTYPE_SOCKET) {
                continue;
            }
            struct socket_fdinfo info{};
            if (proc_pidfdinfo(pid,
                               fds[j].proc_fd,
                               PROC_PIDFDSOCKETINFO,
                               &info,
                               sizeof(info))
                != sizeof(info)) {
                continue;
            }
            const int kind = info.psi.soi_kind;
            if (kind != SOCKINFO_TCP && kind != SOCKINFO_IN) {
                continue;
            }
            const bool isTcp = kind == SOCKINFO_TCP;
            const bool isV6 = info.psi.soi_family == AF_INET6;
            QString local;
            QString remote;
            quint16 localPort = 0;
            quint16 remotePort = 0;
            QString state;
            if (isTcp) {
                // Ports arrive as plain host-order ints; the v4 address sits in
                // the last 4 bytes of the v6-sized field, in network order.
                local = socketAddressString(&info.psi.soi_proto.pri_tcp.tcpsi_ini.insi_laddr, isV6);
                remote = socketAddressString(&info.psi.soi_proto.pri_tcp.tcpsi_ini.insi_faddr, isV6);
                localPort = static_cast<quint16>(info.psi.soi_proto.pri_tcp.tcpsi_ini.insi_lport);
                remotePort = static_cast<quint16>(info.psi.soi_proto.pri_tcp.tcpsi_ini.insi_fport);
                state = macTcpStateName(info.psi.soi_proto.pri_tcp.tcpsi_state);
            } else {
                local = socketAddressString(&info.psi.soi_proto.pri_in.insi_laddr, isV6);
                remote = socketAddressString(&info.psi.soi_proto.pri_in.insi_faddr, isV6);
                localPort = static_cast<quint16>(info.psi.soi_proto.pri_in.insi_lport);
                remotePort = static_cast<quint16>(info.psi.soi_proto.pri_in.insi_fport);
            }
            ConnectionInfo row;
            row.protocol = isTcp ? QStringLiteral("TCP") : QStringLiteral("UDP");
            row.localAddress = local;
            row.localPort = localPort;
            // Unconnected endpoints report a zero remote side.
            if (!(remote.startsWith(QLatin1Char('0')) && remotePort == 0)) {
                row.remoteAddress = remote;
                row.remotePort = remotePort;
            }
            row.state = state;
            row.pid = static_cast<quint32>(pid);
            out.append(row);
        }
    }
    snapshot.connections = out;
}

QString readSysctlString(const char *name)
{
    size_t length = 0;
    if (sysctlbyname(name, nullptr, &length, nullptr, 0) != 0 || length == 0 || length > 4096) {
        return {};
    }
    QByteArray buffer;
    buffer.resize(static_cast<int>(length));
    if (sysctlbyname(name, buffer.data(), &length, nullptr, 0) != 0) {
        return {};
    }
    return QString::fromUtf8(buffer.constData());
}

template <typename T>
bool readSysctlValue(const char *name, T &out)
{
    size_t length = sizeof(out);
    return sysctlbyname(name, &out, &length, nullptr, 0) == 0;
}

void readSystemInfo(MetricsSnapshot &snapshot)
{
    QString model = readSysctlString("machdep.cpu.brand_string");
    if (model.isEmpty()) {
        model = readSysctlString("hw.model");
    }
    snapshot.systemInfo.cpu.model = model.trimmed();
    uint32_t logical = 0;
    uint32_t physical = 0;
    uint32_t packages = 0;
    if (readSysctlValue("hw.ncpu", logical) && logical > 0) {
        snapshot.systemInfo.cpu.logical = logical;
    }
    if (readSysctlValue("hw.physicalcpu", physical) && physical > 0) {
        snapshot.systemInfo.cpu.physical = physical;
    }
    QString topo;
    if (readSysctlValue("hw.packages", packages) && packages > 0) {
        topo = QStringLiteral("%1 package%2")
                   .arg(packages)
                   .arg(packages == 1 ? QString() : QStringLiteral("s"));
    }
    int l1d = 0;
    int l2 = 0;
    int l3 = 0;
    QString caches;
    const auto cachePart = [&](const char *label, const char *key, int &value) {
        if (readSysctlValue(key, value) && value > 0) {
            if (!caches.isEmpty()) {
                caches += QStringLiteral(" · ");
            }
            caches += QStringLiteral("%1 %2").arg(QString::fromLatin1(label),
                                                  formatBytes(static_cast<quint64>(value)));
        }
    };
    cachePart("L1D", "hw.l1dcachesize", l1d);
    cachePart("L2", "hw.l2cachesize", l2);
    cachePart("L3", "hw.l3cachesize", l3);
    if (!caches.isEmpty()) {
        topo += topo.isEmpty() ? caches : QStringLiteral(" · ") + caches;
    }
    snapshot.systemInfo.cpu.topology = topo;
    struct timeval boottime{};
    size_t bootLength = sizeof(boottime);
    if (sysctlbyname("kern.boottime", &boottime, &bootLength, nullptr, 0) == 0) {
        snapshot.bootWallMs =
            static_cast<qint64>(boottime.tv_sec) * 1000 + boottime.tv_usec / 1000;
        snapshot.uptimeSeconds = static_cast<quint64>(
            qMax<qint64>(0, QDateTime::currentSecsSinceEpoch() - static_cast<qint64>(boottime.tv_sec)));
    }
    io_iterator_t it = IO_OBJECT_NULL;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOAccelerator"), &it)
        == KERN_SUCCESS) {
        io_service_t service = IO_OBJECT_NULL;
        int index = 0;
        while ((service = IOIteratorNext(it)) != IO_OBJECT_NULL) {
            CFTypeRef modelProp = IORegistryEntryCreateCFProperty(
                service, CFSTR("model"), kCFAllocatorDefault, 0);
            QString name;
            if (modelProp && CFGetTypeID(modelProp) == CFStringGetTypeID()) {
                name = cfString(static_cast<CFStringRef>(modelProp));
            }
            if (modelProp) {
                CFRelease(modelProp);
            }
            if (name.isEmpty()) {
                name = QStringLiteral("GPU %1").arg(index);
            }
            GpuInfo gpu;
            gpu.name = name;
            snapshot.systemInfo.gpus.append(gpu);
            IOObjectRelease(service);
            ++index;
        }
        IOObjectRelease(it);
    }
}

void readProcesses(PlatformState &state, MetricsSnapshot &snapshot)
{
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_ALL, 0};
    size_t length = 0;
    if (sysctl(mib, 4, nullptr, &length, nullptr, 0) != 0 || length == 0) {
        return;
    }
    QByteArray buffer;
    size_t actual = 0;
    bool enumerated = false;
    for (int attempt = 0; attempt < 3; ++attempt) {
        buffer.resize(static_cast<int>(length));
        actual = length;
        if (sysctl(mib, 4, buffer.data(), &actual, nullptr, 0) == 0) {
            enumerated = true;
            break;
        }
        if (errno != ENOMEM) {
            break;
        }
        length += length / 2 + 4096;
    }
    if (!enumerated || actual < sizeof(kinfo_proc)) {
        return;
    }
    mach_timebase_info_data_t timebase{};
    if (mach_timebase_info(&timebase) != KERN_SUCCESS || timebase.denom == 0) {
        return;
    }
    const qint64 wallMs = steadyMs();
    const double cpuDivisor = qMax(1, QThread::idealThreadCount());
    const auto *processes = reinterpret_cast<const kinfo_proc *>(buffer.constData());
    const quint64 count = actual / sizeof(kinfo_proc);
    char path[PROC_PIDPATHINFO_MAXSIZE];
    for (quint64 i = 0; i < count; ++i) {
        const pid_t pid = processes[i].kp_proc.p_pid;
        if (pid <= 0) {
            continue;
        }
        struct proc_taskinfo task{};
        const bool haveTask =
            proc_pidinfo(pid, PROC_PIDTASKINFO, 0, &task, sizeof(task)) == sizeof(task);
        QString name;
        const int pathLen = proc_pidpath(pid, path, sizeof(path));
        if (pathLen > 0) {
            const QByteArray full(path, qMin(pathLen, static_cast<int>(sizeof(path))));
            const int slash = full.lastIndexOf('/');
            name = QString::fromUtf8(slash >= 0 ? full.mid(slash + 1) : full);
        }
        if (name.isEmpty()) {
            const char *comm = processes[i].kp_proc.p_comm;
            name = QString::fromLatin1(comm,
                                       static_cast<int>(strnlen(comm, sizeof(processes[i].kp_proc.p_comm))));
        }
        if (name.isEmpty()) {
            continue;
        }
        const timeval &started = processes[i].kp_proc.p_starttime;
        ProcessInfo info;
        info.pid = static_cast<quint32>(pid);
        info.ppid = static_cast<quint32>(processes[i].kp_eproc.e_ppid);
        info.startToken =
            static_cast<quint64>(started.tv_sec) * 1000000ULL + static_cast<quint64>(started.tv_usec);
        info.name = name;
        info.startWallMs = static_cast<qint64>(started.tv_sec) * 1000
            + static_cast<qint64>(started.tv_usec) / 1000;
        if (haveTask) {
            // pti times are Mach absolute-time ticks, not nanoseconds.
            const double cpuMs = static_cast<double>(task.pti_total_user + task.pti_total_system)
                * timebase.numer / timebase.denom / 1e6;
            info.rssBytes = task.pti_resident_size;
            info.cpuTimeMs = static_cast<quint64>(cpuMs);
            info.threads = task.pti_threadnum > 0 ? static_cast<int>(task.pti_threadnum) : 0;
            if (const auto percent = state.cpuTracker.update(
                    info.pid, info.startToken, static_cast<quint64>(cpuMs), wallMs)) {
                info.cpuPercent = *percent / cpuDivisor;
            }
        }
        snapshot.processes.append(info);
    }
}

QString readThermalPressureState()
{
    switch (tmog_thermalState()) {
    case 0:
        return QStringLiteral("nominal");
    case 1:
        return QStringLiteral("fair");
    case 2:
        return QStringLiteral("serious");
    case 3:
        return QStringLiteral("critical");
    default:
        return {};
    }
}

void markThermalUnavailable(MetricsSnapshot &snapshot, const QString &reason)
{
    snapshot.thermal.cpuDieC = Reading::unavailable(reason);
    snapshot.thermal.gpuDieC = Reading::unavailable(reason);
    snapshot.thermal.ssdC = Reading::unavailable(reason);
    snapshot.thermal.batteryC = Reading::unavailable(reason);
    snapshot.thermal.fans.clear();
    snapshot.thermal.fansAvailable = false;
}

void sampleThermal(PlatformState &state, MetricsSnapshot &snapshot, double elapsedSeconds)
{
    state.smcTimeSinceSweep += elapsedSeconds;
    state.smcTimeSinceDiscovery += elapsedSeconds;
    snapshot.thermal.pressureState = readThermalPressureState();
    if (state.smcTimeSinceSweep < 5.0) {
        if (state.smcHasCache) {
            const QString pressure = snapshot.thermal.pressureState;
            snapshot.thermal = state.smcCached;
            snapshot.thermal.pressureState = pressure;
        } else {
            markThermalUnavailable(snapshot, state.smcLastError);
        }
        return;
    }
    if (!state.smcConnection) {
        io_service_t service = IOServiceGetMatchingService(
            kIOMainPortDefault, IOServiceMatching("AppleSMC"));
        if (service != IO_OBJECT_NULL) {
            io_connect_t conn = IO_OBJECT_NULL;
            if (IOServiceOpen(service, mach_task_self(), 0, &conn) == KERN_SUCCESS) {
                state.smcConnection = static_cast<uint64_t>(conn);
            }
            IOObjectRelease(service);
        }
    }
    if (!state.smcConnection) {
        state.smcLastError = QStringLiteral("SMC user client unavailable");
        markThermalUnavailable(snapshot, state.smcLastError);
        state.smcTimeSinceSweep = 0.0;
        return;
    }
    const io_connect_t conn = static_cast<io_connect_t>(state.smcConnection);
    const bool missingDie = !smcDomainPresent(state, SmcDomain::CpuP)
        || !smcDomainPresent(state, SmcDomain::CpuE)
        || !smcDomainPresent(state, SmcDomain::Gpu);
    if ((state.smcDiscoveryIncomplete || missingDie) && state.smcTimeSinceDiscovery >= 300.0) {
        state.smcDiscoveryIncomplete = false;
        smcProbeCandidates(state, conn);
        const bool foundDie = smcDomainPresent(state, SmcDomain::CpuP)
            || smcDomainPresent(state, SmcDomain::CpuE)
            || smcDomainPresent(state, SmcDomain::Gpu);
        if (!foundDie && !state.smcEnumerated) {
            state.smcEnumerated = true;
            smcEnumerateAll(state, conn);
        }
        state.smcFanCount = smcFanCount(conn);
        state.smcTimeSinceDiscovery = 0.0;
    }

    QVector<double> cpuValues;
    QVector<double> gpuValues;
    QVector<double> ssdValues;
    QVector<double> batteryValues;
    for (const SmcDiscoveredKey &key : state.smcKeys) {
        const auto value = smcReadFloat(conn, key.code);
        if (!value || !smcIsPlausibleReading(*value)) {
            continue;
        }
        switch (key.domain) {
        case SmcDomain::CpuP:
        case SmcDomain::CpuE:
            cpuValues.append(*value);
            break;
        case SmcDomain::Gpu:
            gpuValues.append(*value);
            break;
        case SmcDomain::Ssd:
            ssdValues.append(*value);
            break;
        case SmcDomain::Battery:
            batteryValues.append(*value);
            break;
        case SmcDomain::Ignored:
            break;
        }
    }

    const auto domainReading = [](const QVector<double> &values, const QString &what) {
        const SmcDomainMax peak = smcMax(values);
        if (!peak.present) {
            return Reading::unavailable(
                QStringLiteral("No %1 sensors discovered").arg(what));
        }
        double total = 0.0;
        for (double value : values) {
            total += value;
        }
        const double average = total / static_cast<double>(values.size());
        return Reading::available(
            peak.max,
            QStringLiteral("Max of %1 sensors · avg %2°C").arg(values.size()).arg(average, 0, 'f', 1));
    };
    snapshot.thermal.cpuDieC = domainReading(cpuValues, QStringLiteral("CPU die"));
    snapshot.thermal.gpuDieC = domainReading(gpuValues, QStringLiteral("GPU die"));
    snapshot.thermal.ssdC = domainReading(ssdValues, QStringLiteral("SSD"));
    snapshot.thermal.batteryC = domainReading(batteryValues, QStringLiteral("battery"));

    const int fans = qMin(state.smcFanCount, 8);
    for (int i = 0; i < fans; ++i) {
        const char digit = static_cast<char>('0' + i);
        char actual[4] = {'F', digit, 'A', 'c'};
        const auto rpm = smcReadFloat(conn, smcFourCC(actual));
        if (!rpm) {
            continue;
        }
        ThermalSnapshot::Fan fan;
        fan.actualRpm = *rpm;
        char target[4] = {'F', digit, 'T', 'g'};
        char minimum[4] = {'F', digit, 'M', 'n'};
        char maximum[4] = {'F', digit, 'M', 'x'};
        if (const auto value = smcReadFloat(conn, smcFourCC(target))) {
            fan.targetRpm = *value;
        }
        if (const auto value = smcReadFloat(conn, smcFourCC(minimum))) {
            fan.minRpm = *value;
        }
        if (const auto value = smcReadFloat(conn, smcFourCC(maximum))) {
            fan.maxRpm = *value;
        }
        snapshot.thermal.fans.append(fan);
    }
    snapshot.thermal.fansAvailable = true;

    state.smcCached = snapshot.thermal;
    state.smcHasCache = true;
    state.smcTimeSinceSweep = 0.0;
}

void sampleGpuUtilization(MetricsSnapshot &snapshot)
{
    io_iterator_t it = IO_OBJECT_NULL;
    if (IOServiceGetMatchingServices(
            kIOMainPortDefault, IOServiceMatching("IOAccelerator"), &it)
        != KERN_SUCCESS) {
        snapshot.gpu.utilization =
            Reading::unavailable(QStringLiteral("IOAccelerator unavailable"));
        return;
    }
    int64_t best = -1;
    io_service_t service = IO_OBJECT_NULL;
    while ((service = IOIteratorNext(it)) != IO_OBJECT_NULL) {
        CFTypeRef stats = IORegistryEntryCreateCFProperty(
            service, CFSTR("PerformanceStatistics"), kCFAllocatorDefault, 0);
        if (stats && CFGetTypeID(stats) == CFDictionaryGetTypeID()) {
            int64_t percent = 0;
            if (cfInt64(CFDictionaryGetValue(static_cast<CFDictionaryRef>(stats),
                                            CFSTR("Device Utilization %")),
                        percent)) {
                best = qMax(best, percent);
            }
        }
        if (stats) {
            CFRelease(stats);
        }
        IOObjectRelease(service);
    }
    IOObjectRelease(it);
    if (best < 0) {
        snapshot.gpu.utilization =
            Reading::unavailable(QStringLiteral("Device utilization not published"));
        return;
    }
    snapshot.gpu.utilization = Reading::available(
        qBound(0.0, static_cast<double>(best), 100.0),
        QStringLiteral("Highest across GPU accelerators"));
}

void sampleBatteryFlow(MetricsSnapshot &snapshot)
{
    io_service_t service = IOServiceGetMatchingService(
        kIOMainPortDefault, IOServiceMatching("AppleSmartBattery"));
    if (service == IO_OBJECT_NULL) {
        snapshot.power.batteryFlowW =
            Reading::unavailable(QStringLiteral("No battery (desktop Mac)"));
        snapshot.power.batteryPercent = Reading::unavailable(QStringLiteral("No battery"));
        snapshot.power.batteryState = QStringLiteral("No battery");
        return;
    }
    CFTypeRef voltage = IORegistryEntryCreateCFProperty(
        service, CFSTR("Voltage"), kCFAllocatorDefault, 0);
    CFTypeRef amperage = IORegistryEntryCreateCFProperty(
        service, CFSTR("Amperage"), kCFAllocatorDefault, 0);
    CFTypeRef currentCapacity = IORegistryEntryCreateCFProperty(
        service, CFSTR("CurrentCapacity"), kCFAllocatorDefault, 0);
    CFTypeRef maxCapacity = IORegistryEntryCreateCFProperty(
        service, CFSTR("MaxCapacity"), kCFAllocatorDefault, 0);
    CFTypeRef isCharging = IORegistryEntryCreateCFProperty(
        service, CFSTR("IsCharging"), kCFAllocatorDefault, 0);
    CFTypeRef externalConnected = IORegistryEntryCreateCFProperty(
        service, CFSTR("ExternalConnected"), kCFAllocatorDefault, 0);
    int64_t millivolts = 0;
    int64_t milliamps = 0;
    const bool ok =
        cfInt64(voltage, millivolts) && cfInt64(amperage, milliamps) && millivolts > 0;
    int64_t current = 0;
    int64_t maximum = 0;
    const bool haveCapacity = cfInt64(currentCapacity, current) && cfInt64(maxCapacity, maximum)
        && maximum > 0;
    const bool external = externalConnected
        && CFGetTypeID(externalConnected) == CFBooleanGetTypeID()
        && externalConnected == kCFBooleanTrue;
    const bool charging = isCharging && CFGetTypeID(isCharging) == CFBooleanGetTypeID()
        && isCharging == kCFBooleanTrue;
    const CFTypeRef props[6] = {
        voltage, amperage, currentCapacity, maxCapacity, isCharging, externalConnected,
    };
    for (CFTypeRef prop : props) {
        if (prop) {
            CFRelease(prop);
        }
    }
    IOObjectRelease(service);
    snapshot.power.batteryState =
        external ? (charging ? QStringLiteral("Charging") : QStringLiteral("AC Power"))
                 : QStringLiteral("On battery");
    if (haveCapacity) {
        snapshot.power.batteryPercent = Reading::available(
            100.0 * static_cast<double>(current) / static_cast<double>(maximum),
            snapshot.power.batteryState);
    } else {
        snapshot.power.batteryPercent =
            Reading::unavailable(QStringLiteral("Battery level unknown"));
    }
    if (!ok) {
        snapshot.power.batteryFlowW =
            Reading::unavailable(QStringLiteral("Battery telemetry unavailable"));
        return;
    }
    const double watts =
        static_cast<double>(millivolts) * static_cast<double>(milliamps) / 1e6;
    snapshot.power.batteryFlowW = Reading::available(
        watts,
        QStringLiteral("%1 mV · %2 mA (positive charges)").arg(millivolts).arg(milliamps));
}

void sampleEnergyGpu(PlatformState &state, MetricsSnapshot &snapshot, double elapsedSeconds)
{
    sampleGpuUtilization(snapshot);
    sampleBatteryFlow(snapshot);

    const auto noDelta = [](bool firstTick, const QString &what) {
        return firstTick
            ? Reading::pending(QStringLiteral("Collecting first %1 delta").arg(what))
            : Reading::unavailable(QStringLiteral("IOReport sample failed"));
    };

    IorFns &fns = iorFns();
    if (!fns.ready) {
        const QString reason = QStringLiteral("IOReport SPI unavailable");
        snapshot.power.macWatts = Reading::unavailable(reason);
        snapshot.power.cpuWatts = Reading::unavailable(reason);
        snapshot.power.gpuWatts = Reading::unavailable(reason);
        snapshot.power.aneWatts = Reading::unavailable(reason);
        snapshot.gpu.awake = Reading::unavailable(reason);
        snapshot.gpu.clockMHz = Reading::unavailable(reason);
        snapshot.gpu.limitedShare = Reading::unavailable(reason);
        return;
    }

    if (!iorEnsureSub(fns, state.iorEnergy, CFSTR("Energy Model"), nullptr)) {
        const QString reason = QStringLiteral("Energy Model subscription failed");
        snapshot.power.macWatts = Reading::unavailable(reason);
        snapshot.power.cpuWatts = Reading::unavailable(reason);
        snapshot.power.gpuWatts = Reading::unavailable(reason);
        snapshot.power.aneWatts = Reading::unavailable(reason);
    } else {
        bool firstTick = false;
        CFDictionaryRef delta = iorDelta(fns, state.iorEnergy, firstTick);
        if (!delta) {
            const Reading reading = noDelta(firstTick, QStringLiteral("energy"));
            snapshot.power.macWatts = reading;
            snapshot.power.cpuWatts = reading;
            snapshot.power.gpuWatts = reading;
            snapshot.power.aneWatts = reading;
        } else if (elapsedSeconds <= 0.0) {
            CFRelease(delta);
            const Reading reading = Reading::pending(QStringLiteral("Clock did not advance"));
            snapshot.power.macWatts = reading;
            snapshot.power.cpuWatts = reading;
            snapshot.power.gpuWatts = reading;
            snapshot.power.aneWatts = reading;
        } else {
            double cpu = 0.0;
            double gpu = 0.0;
            double ane = 0.0;
            bool sawCpu = false;
            bool sawGpu = false;
            bool sawAne = false;
            for (const IorChannelView &channel : iorChannels(fns, delta)) {
                if (channel.format != 1) {
                    continue;
                }
                if (channel.name == QStringLiteral("GPU Energy")) {
                    gpu += iorJoules(fns, channel.dict);
                    sawGpu = true;
                } else if (channel.name == QStringLiteral("CPU Energy")) {
                    cpu += iorJoules(fns, channel.dict);
                    sawCpu = true;
                } else if (channel.name.startsWith(QStringLiteral("ANE"))) {
                    ane += iorJoules(fns, channel.dict);
                    sawAne = true;
                }
            }
            CFRelease(delta);
            snapshot.power.cpuWatts = sawCpu
                ? Reading::available(cpu / elapsedSeconds)
                : Reading::unavailable(QStringLiteral("CPU Energy channel not published"));
            snapshot.power.gpuWatts = sawGpu
                ? Reading::available(gpu / elapsedSeconds)
                : Reading::unavailable(QStringLiteral("GPU Energy channel not published"));
            snapshot.power.aneWatts = sawAne
                ? Reading::available(ane / elapsedSeconds)
                : Reading::unavailable(QStringLiteral("ANE channels not published"));
            if (sawCpu && sawGpu && sawAne) {
                snapshot.power.macWatts = Reading::available(
                    (cpu + gpu + ane) / elapsedSeconds,
                    QStringLiteral("Sum of CPU, GPU and ANE domains"));
            } else {
                snapshot.power.macWatts =
                    Reading::unavailable(QStringLiteral("Domain channels missing"));
            }
        }
    }

    if (!iorEnsureSub(
            fns, state.iorGpuPerf, CFSTR("GPU Stats"), CFSTR("GPU Performance States"))) {
        const QString reason = QStringLiteral("GPU performance states unavailable");
        snapshot.gpu.awake = Reading::unavailable(reason);
        snapshot.gpu.clockMHz = Reading::unavailable(reason);
    } else {
        bool firstTick = false;
        CFDictionaryRef delta = iorDelta(fns, state.iorGpuPerf, firstTick);
        if (!delta) {
            const Reading reading = noDelta(firstTick, QStringLiteral("GPU"));
            snapshot.gpu.awake = reading;
            snapshot.gpu.clockMHz = reading;
        } else {
            QVector<GpuPState> states;
            for (const IorChannelView &channel : iorChannels(fns, delta)) {
                if (channel.format != 2) {
                    continue;
                }
                const QVector<GpuPState> found = iorStates(fns, channel.dict);
                if (!found.isEmpty()) {
                    states = found;
                }
            }
            CFRelease(delta);
            quint64 total = 0;
            quint64 off = 0;
            for (const GpuPState &entry : states) {
                total += entry.residency;
                if (entry.name.compare(QStringLiteral("OFF"), Qt::CaseInsensitive) == 0) {
                    off += entry.residency;
                }
            }
            if (states.isEmpty() || total == 0) {
                const QString reason = QStringLiteral("No GPU residency data");
                snapshot.gpu.awake = Reading::unavailable(reason);
                snapshot.gpu.clockMHz = Reading::unavailable(reason);
            } else {
                const double awakePct =
                    100.0 * (1.0 - static_cast<double>(off) / static_cast<double>(total));
                snapshot.gpu.awake = Reading::available(
                    awakePct, QStringLiteral("P-state residency"));
                if (!state.iorFreqTableTried) {
                    state.iorFreqTableTried = true;
                    state.iorFreqTable = iorReadFreqTable();
                }
                const QVector<double> table = decodeGpuFreqTable(state.iorFreqTable);
                if (table.isEmpty()) {
                    snapshot.gpu.clockMHz = Reading::unavailable(
                        QStringLiteral("Frequency table not published"));
                } else if (const auto mhz = gpuEffectiveMHz(table, states)) {
                    snapshot.gpu.clockMHz = Reading::available(
                        *mhz, QStringLiteral("Residency-weighted P-state mean"));
                } else {
                    snapshot.gpu.clockMHz =
                        Reading::unavailable(QStringLiteral("Clock states unnamed"));
                }
            }
        }
    }

    if (!iorEnsureSub(fns,
                      state.iorGpuLimits,
                      CFSTR("GPU Stats"),
                      CFSTR("CLTM-induced GPU Performance States"))) {
        snapshot.gpu.limitedShare =
            Reading::unavailable(QStringLiteral("Limit states not published"));
    } else {
        bool firstTick = false;
        CFDictionaryRef delta = iorDelta(fns, state.iorGpuLimits, firstTick);
        if (!delta) {
            snapshot.gpu.limitedShare = noDelta(firstTick, QStringLiteral("GPU limits"));
        } else {
            quint64 total = 0;
            quint64 limited = 0;
            bool saw = false;
            for (const IorChannelView &channel : iorChannels(fns, delta)) {
                if (channel.format != 2) {
                    continue;
                }
                for (const GpuPState &entry : iorStates(fns, channel.dict)) {
                    saw = true;
                    total += entry.residency;
                    if (!entry.name.toUpper().startsWith(QStringLiteral("NO_"))) {
                        limited += entry.residency;
                    }
                }
            }
            CFRelease(delta);
            if (!saw || total == 0) {
                snapshot.gpu.limitedShare =
                    Reading::unavailable(QStringLiteral("Limit states not published"));
            } else {
                snapshot.gpu.limitedShare = Reading::available(
                    100.0 * static_cast<double>(limited) / static_cast<double>(total),
                    QStringLiteral("Share in thermal/power limit states"));
            }
        }
    }
}

struct LaunchctlResult
{
    bool started = false;
    int exitCode = -1;
    QByteArray output;
};

static LaunchctlResult runLaunchctl(const QStringList &args)
{
    LaunchctlResult result;
    QProcess process;
    process.setProgram(QStringLiteral("launchctl"));
    process.setArguments(args);
    process.start();
    if (!process.waitForStarted(5000)) {
        return result;
    }
    result.started = true;
    if (!process.waitForFinished(10000)) {
        process.kill();
        process.waitForFinished(2000);
        return result;
    }
    result.exitCode = process.exitCode();
    result.output = process.readAllStandardOutput();
    return result;
}

static QVector<LaunchdPlist> scanLaunchdPlists(const QStringList &dirs,
                                               QHash<QString, bool> &disabledKeys)
{
    QVector<LaunchdPlist> out;
    for (const QString &dir : dirs) {
        const QStringList files =
            QDir(dir).entryList({QStringLiteral("*.plist")}, QDir::Files);
        for (const QString &file : files) {
            const QString path = dir + QLatin1Char('/') + file;
            QSettings plist(path, QSettings::NativeFormat);
            const QString label = plist.value(QStringLiteral("Label")).toString();
            if (label.isEmpty()) {
                continue;
            }
            LaunchdPlist entry;
            entry.label = label;
            entry.path = path;
            entry.runAtLoad = plist.value(QStringLiteral("RunAtLoad"), false).toBool();
            entry.keepAlive = !plist.value(QStringLiteral("KeepAlive")).isNull();
            if (plist.value(QStringLiteral("Disabled"), false).toBool()) {
                disabledKeys.insert(label, true);
            }
            out.append(entry);
        }
    }
    return out;
}

static QVector<MacBundle> scanAppBundles()
{
    QVector<MacBundle> out;
    const QStringList dirs{QStringLiteral("/Applications"),
                           QDir::homePath() + QStringLiteral("/Applications")};
    for (const QString &dir : dirs) {
        const QDir apps(dir);
        if (!apps.exists()) {
            continue;
        }
        const QStringList bundles =
            apps.entryList({QStringLiteral("*.app")}, QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &bundle : bundles) {
            const QString path = apps.filePath(bundle);
            MacBundle entry;
            entry.path = path;
            entry.name = bundle.left(bundle.size() - 4);
            QSettings info(path + QStringLiteral("/Contents/Info.plist"),
                           QSettings::NativeFormat);
            entry.version = info.value(QStringLiteral("CFBundleShortVersionString")).toString();
            if (entry.version.isEmpty()) {
                entry.version = info.value(QStringLiteral("CFBundleVersion")).toString();
            }
            out.append(entry);
        }
    }
    return out;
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
    QString error;
    const QVector<MacBundle> bundles = scanAppBundles();
    QHash<QString, quint64> sizes;
    if (!bundles.isEmpty()) {
        QStringList args{QStringLiteral("-sk")};
        for (const MacBundle &bundle : bundles) {
            args.append(bundle.path);
        }
        QProcess du;
        du.setProgram(QStringLiteral("du"));
        du.setArguments(args);
        du.start();
        if (du.waitForStarted(5000)) {
            // du exits nonzero when any subtree is unreadable but still prints
            // the sizes it could read, so partial output is kept. The budget is
            // deliberately small: this runs inside a sample, and a cold disk can
            // take minutes to size every bundle. Bundles that are still unmeasured
            // keep an unknown size (shown as "—") and are retried on the next
            // enumeration a minute later, instead of freezing the window.
            if (!du.waitForFinished(4000)) {
                du.kill();
                du.waitForFinished(2000);
            }
            sizes = parseDuSizes(du.readAllStandardOutput());
        }
    }
    out = joinMacApps(bundles, sizes);
    if (out.isEmpty()) {
        error = QStringLiteral("No applications found");
    }
    state.appsCache = out;
    state.appsErrorCache = error;
    state.appsEnumMs = now;
    snapshot.apps = out;
    snapshot.appsError = error;
}

void readServices(PlatformState &state, MetricsSnapshot &snapshot)
{
    const bool systemScope = ::geteuid() == 0;
    snapshot.servicesScope =
        systemScope ? QStringLiteral("System daemons") : QStringLiteral("User agents");
    const qint64 now = steadyMs();
    if (state.servicesEnumMs != 0 && now - state.servicesEnumMs < 5000) {
        snapshot.services = state.servicesCache;
        snapshot.servicesError = state.servicesErrorCache;
        return;
    }
    if (state.servicesPlistEnumMs == 0 || now - state.servicesPlistEnumMs >= 60000) {
        const QStringList dirs = systemScope
            ? QStringList{QStringLiteral("/System/Library/LaunchDaemons"),
                          QStringLiteral("/Library/LaunchDaemons")}
            : QStringList{QDir::homePath() + QStringLiteral("/Library/LaunchAgents"),
                          QStringLiteral("/Library/LaunchAgents"),
                          QStringLiteral("/System/Library/LaunchAgents")};
        state.servicesPlistDisabledCache.clear();
        state.servicesPlistCache =
            scanLaunchdPlists(dirs, state.servicesPlistDisabledCache);
        state.servicesPlistEnumMs = now;
    }
    const QString domain = systemScope
        ? QStringLiteral("system")
        : QStringLiteral("user/%1").arg(::getuid());
    const LaunchctlResult listed = runLaunchctl({QStringLiteral("list")});
    const LaunchctlResult disabledOut =
        runLaunchctl({QStringLiteral("print-disabled"), domain});
    QVector<LaunchdJob> jobs;
    if (listed.started && listed.exitCode == 0) {
        parseLaunchctlList(listed.output, jobs);
    }
    QHash<QString, bool> disabled = state.servicesPlistDisabledCache;
    if (disabledOut.started && disabledOut.exitCode == 0) {
        const QHash<QString, bool> printed = parsePrintDisabled(disabledOut.output);
        for (auto it = printed.constBegin(); it != printed.constEnd(); ++it) {
            disabled.insert(it.key(), it.value());
        }
    }
    state.servicesCache = joinLaunchdServices(jobs, disabled, state.servicesPlistCache);
    state.servicesErrorCache.clear();
    state.servicesEnumMs = now;
    snapshot.services = state.servicesCache;
    snapshot.servicesError = state.servicesErrorCache;
}

void readUsers(PlatformState &state, MetricsSnapshot &snapshot)
{
    readUtmpxSessions(snapshot);
    const qint64 now = steadyMs();
    if (state.usersEnumMs != 0 && now - state.usersEnumMs < 60000) {
        snapshot.users = state.usersCache;
        snapshot.usersError = state.usersErrorCache;
        return;
    }
    QString error;
    state.usersCache = enumerateUsersMac(error);
    state.usersErrorCache = error;
    state.usersEnumMs = now;
    snapshot.users = state.usersCache;
    snapshot.usersError = state.usersErrorCache;
}

void readCoresMac(PlatformState &state, MetricsSnapshot &snapshot)
{
    natural_t cpuCount = 0;
    processor_info_array_t info = nullptr;
    mach_msg_type_number_t infoCount = 0;
    if (host_processor_info(mach_host_self(),
                            PROCESSOR_CPU_LOAD_INFO,
                            &cpuCount,
                            &info,
                            &infoCount)
            != KERN_SUCCESS
        || info == nullptr || cpuCount == 0) {
        snapshot.cores.append(CoreLoad{
            QStringLiteral("CPU"), Reading::unavailable(QStringLiteral("host_processor_info failed"))});
        return;
    }

    const auto *loads = reinterpret_cast<const processor_cpu_load_info_data_t *>(info);
    const int coreCount = static_cast<int>(cpuCount);
    QVector<CpuTimes> current;
    current.reserve(coreCount);
    snapshot.cores.reserve(coreCount);
    for (natural_t index = 0; index < cpuCount; ++index) {
        CpuTimes times;
        times.user = loads[index].cpu_ticks[CPU_STATE_USER];
        times.system = loads[index].cpu_ticks[CPU_STATE_SYSTEM];
        times.idle = loads[index].cpu_ticks[CPU_STATE_IDLE];
        times.nice = loads[index].cpu_ticks[CPU_STATE_NICE];
        current.append(times);

        const QString label = QStringLiteral("CPU %1").arg(index);
        // Compare against the previous sample's count, not the vector being filled.
        if (!state.hasCoreCpu || state.coreCpu.size() != coreCount) {
            snapshot.cores.append(
                CoreLoad{label, Reading::pending(QStringLiteral("Collecting first CPU delta"))});
            continue;
        }
        const CpuTimes &previous = state.coreCpu.at(static_cast<int>(index));
        if (times.total() < previous.total() || times.idleTotal() < previous.idleTotal()) {
            snapshot.cores.append(
                CoreLoad{label, Reading::unavailable(QStringLiteral("CPU counters reset"))});
            continue;
        }
        const quint64 total = times.total() - previous.total();
        const quint64 idle = times.idleTotal() - previous.idleTotal();
        const auto percent = total > 0 && idle <= total
            ? percentage(total - idle, total)
            : std::nullopt;
        snapshot.cores.append(
            CoreLoad{label,
                     percent ? Reading::available(*percent)
                             : Reading::unavailable(QStringLiteral("Core did not advance"))});
    }
    vm_deallocate(mach_task_self(),
                  reinterpret_cast<vm_address_t>(info),
                  infoCount * sizeof(integer_t));
    state.coreCpu = current;
    state.hasCoreCpu = true;
}

MetricsSnapshot samplePlatform(PlatformState &state, double elapsedSeconds)
{
    MetricsSnapshot snapshot;

    host_cpu_load_info_data_t load{};
    mach_msg_type_number_t loadCount = HOST_CPU_LOAD_INFO_COUNT;
    if (host_statistics(mach_host_self(),
                        HOST_CPU_LOAD_INFO,
                        reinterpret_cast<host_info_t>(&load),
                        &loadCount) == KERN_SUCCESS) {
        const quint64 user = load.cpu_ticks[CPU_STATE_USER];
        const quint64 system = load.cpu_ticks[CPU_STATE_SYSTEM];
        const quint64 idle = load.cpu_ticks[CPU_STATE_IDLE];
        const quint64 nice = load.cpu_ticks[CPU_STATE_NICE];

        if (state.hasCpu) {
            if (user >= state.cpu.user && system >= state.cpu.system && idle >= state.cpu.idle
                && nice >= state.cpu.nice) {
                const quint64 userDelta = user - state.cpu.user;
                const quint64 systemDelta = system - state.cpu.system;
                const quint64 niceDelta = nice - state.cpu.nice;
                const quint64 idleDelta = idle - state.cpu.idle;
                const quint64 totalDelta = userDelta + systemDelta + niceDelta + idleDelta;
                const quint64 busyDelta = userDelta + systemDelta + niceDelta;
                const auto percent = totalDelta > 0 && busyDelta <= totalDelta
                    ? percentage(busyDelta, totalDelta)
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

        state.cpu.user = user;
        state.cpu.system = system;
        state.cpu.idle = idle;
        state.cpu.nice = nice;
        state.hasCpu = true;
    } else {
        snapshot.cpuPercent = Reading::unavailable(QStringLiteral("host_statistics failed for CPU"));
    }

    quint64 totalMemory = 0;
    size_t memorySize = sizeof(totalMemory);
    if (sysctlbyname("hw.memsize", &totalMemory, &memorySize, nullptr, 0) == 0
        && totalMemory > 0) {
        vm_statistics64_data_t memory{};
        mach_msg_type_number_t memoryCount = HOST_VM_INFO64_COUNT;
        vm_size_t pageSize = 0;
        if (host_statistics64(mach_host_self(),
                              HOST_VM_INFO64,
                              reinterpret_cast<host_info64_t>(&memory),
                              &memoryCount) == KERN_SUCCESS
            && host_page_size(mach_host_self(), &pageSize) == KERN_SUCCESS) {
            TaxonomyInput input;
            input.wirePages = memory.wire_count;
            input.compressorPages = memory.compressor_page_count;
            input.internalPages = memory.internal_page_count;
            input.purgeablePages = memory.purgeable_count;
            input.externalPages = memory.external_page_count;
            input.pageSize = pageSize;
            input.totalRam = totalMemory;
            struct xsw_usage swapUsage
            {
            };
            size_t swapSize = sizeof(swapUsage);
            if (sysctlbyname("vm.swapusage", &swapUsage, &swapSize, nullptr, 0) == 0) {
                input.swapUsed = swapUsage.xsu_used;
                snapshot.systemInfo.swapTotal = swapUsage.xsu_total;
            }
            const MemoryTaxonomy taxonomy = computeMemoryTaxonomy(input);
            snapshot.memoryTaxonomy = taxonomy;
            const quint64 used =
                taxonomy.wiredBytes + taxonomy.appBytes + taxonomy.compressedBytes;
            snapshot.memoryTotalBytes = totalMemory;
            snapshot.memoryUsedBytes = qMin(used, totalMemory);
            const auto percent = percentage(snapshot.memoryUsedBytes, totalMemory);
            snapshot.memoryPercent = percent
                ? Reading::available(
                      *percent,
                      QStringLiteral("%1 of %2 · %3 cached")
                          .arg(formatBytes(snapshot.memoryUsedBytes),
                               formatBytes(totalMemory),
                               formatBytes(taxonomy.cachedBytes)))
                : Reading::unavailable(QStringLiteral("Memory reports no capacity"));

            int pressureRaw = 0;
            size_t pressureSize = sizeof(pressureRaw);
            if (sysctlbyname("kern.memorystatus_vm_pressure_level",
                             &pressureRaw,
                             &pressureSize,
                             nullptr,
                             0) == 0
                && (pressureRaw == 1 || pressureRaw == 2 || pressureRaw == 4)) {
                MemoryPressureLevel level = MemoryPressureLevel::Normal;
                QString levelLabel = QStringLiteral("normal");
                if (pressureRaw == 2) {
                    level = MemoryPressureLevel::Warning;
                    levelLabel = QStringLiteral("warning");
                } else if (pressureRaw == 4) {
                    level = MemoryPressureLevel::Critical;
                    levelLabel = QStringLiteral("critical");
                }
                const quint64 load = taxonomy.compressedBytes + taxonomy.swapBytes;
                double trend = 0.0;
                if (state.hasPressure && elapsedSeconds > 0.0) {
                    const quint64 growth = load >= state.pressurePrevLoad
                        ? load - state.pressurePrevLoad
                        : 0;
                    trend = trendSignal(static_cast<double>(growth) / elapsedSeconds);
                }
                const double index = computePressureIndex(
                    level, taxonomy.compressedBytes, taxonomy.swapBytes, totalMemory, trend);
                snapshot.pressureLevel = level;
                snapshot.memoryPressureIndex = Reading::available(
                    index,
                    QStringLiteral("%1 band · %2 compressed + %3 swap")
                        .arg(levelLabel,
                             formatBytes(taxonomy.compressedBytes),
                             formatBytes(taxonomy.swapBytes)));
                if (state.hasPressure && state.pressurePrevLevel != pressureRaw) {
                    snapshot.pressureTransitionMs = QDateTime::currentMSecsSinceEpoch();
                }
                state.pressurePrevLoad = load;
                state.pressurePrevLevel = pressureRaw;
                state.hasPressure = true;
            } else {
                snapshot.memoryPressureIndex = Reading::unavailable(
                    QStringLiteral("Pressure level sysctl unavailable or unrecognized"));
            }
        } else {
            snapshot.memoryPercent =
                Reading::unavailable(QStringLiteral("host_statistics64 failed for memory"));
        }
    } else {
        snapshot.memoryPercent = Reading::unavailable(QStringLiteral("hw.memsize is unavailable"));
    }

    readProcesses(state, snapshot);
    readCoresMac(state, snapshot);
    readSystemInfo(snapshot);
    readStartup(state, snapshot);
    readConnections(snapshot);
    readUsers(state, snapshot);
    readServices(state, snapshot);
    readInstalledApps(state, snapshot);
    // Apple publishes no core-frequency counter; speed is Apple-managed.
    const QString freqReason = QStringLiteral("Apple does not publish core frequencies");
    snapshot.frequency.averageMHz = Reading::unavailable(freqReason);
    snapshot.frequency.maxMHz = Reading::unavailable(freqReason);
    sampleThermal(state, snapshot, elapsedSeconds);
    sampleEnergyGpu(state, snapshot, elapsedSeconds);
    readStorage(snapshot);
    readProcessPressure(snapshot);

    const auto network = readNetworkCounters();
    if (network) {
        snapshot.networkDownTotalBytes = network->receiveBytes;
        snapshot.networkUpTotalBytes = network->transmitBytes;

        if (state.hasNetwork) {
            const auto down =
                counterRate(network->receiveBytes, state.networkReceive, elapsedSeconds);
            const auto up =
                counterRate(network->transmitBytes, state.networkTransmit, elapsedSeconds);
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

        state.networkReceive = network->receiveBytes;
        state.networkTransmit = network->transmitBytes;
        state.hasNetwork = true;
    } else {
        const QString reason = QStringLiteral("Cannot read interface counters");
        snapshot.networkDownPerSecond = Reading::unavailable(reason);
        snapshot.networkUpPerSecond = Reading::unavailable(reason);
    }

    return snapshot;
}

} // namespace tmog::detail
