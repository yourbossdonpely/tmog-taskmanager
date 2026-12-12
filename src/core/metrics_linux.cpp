#include "core/metrics_internal.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QStringList>
#include <QThread>

#include <unistd.h>

#include <sys/statvfs.h>

namespace tmog::detail {

namespace {

QByteArray readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return file.readAll();
}

QByteArray readFile(const char *path)
{
    return readFile(QString::fromLatin1(path));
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

} // namespace

void readProcesses(PlatformState &state, MetricsSnapshot &snapshot)
{
    const long hz = sysconf(_SC_CLK_TCK);
    const long pageSize = sysconf(_SC_PAGESIZE);
    if (hz <= 0 || pageSize <= 0) {
        return;
    }
    qint64 bootMs = 0;
    QFile statBoot(QStringLiteral("/proc/stat"));
    if (statBoot.open(QIODevice::ReadOnly)) {
        const QByteArray contents = statBoot.readAll();
        const int at = contents.indexOf("btime ");
        if (at >= 0) {
            bool bootOk = false;
            const quint64 btime = contents.mid(at + 6).split(' ').value(0).toULongLong(&bootOk);
            if (bootOk) {
                bootMs = static_cast<qint64>(btime) * 1000;
            }
        }
    }
    const qint64 wallMs = steadyMs();
    const double cpuDivisor = qMax(1, QThread::idealThreadCount());
    const QStringList entries =
        QDir(QStringLiteral("/proc")).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &entry : entries) {
        bool pidOk = false;
        const uint pid = entry.toUInt(&pidOk);
        if (!pidOk || pid == 0) {
            continue;
        }
        QFile statFile(QStringLiteral("/proc/%1/stat").arg(pid));
        if (!statFile.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QByteArray stat = statFile.readAll();
        statFile.close();
        const int openParen = stat.indexOf('(');
        const int closeParen = stat.lastIndexOf(')');
        if (openParen < 0 || closeParen <= openParen) {
            continue;
        }
        const QString comm =
            QString::fromLocal8Bit(stat.mid(openParen + 1, closeParen - openParen - 1));
        // Fields after (comm): state(3) ppid(4) ... utime(14) stime(15) ...
        // num_threads(20) ... starttime(22) ... rss(24).
        const QList<QByteArray> fields = stat.mid(closeParen + 2).split(' ');
        if (fields.size() < 22) {
            continue;
        }
        bool ok = false;
        const quint64 ppid = fields.at(1).toULongLong(&ok);
        if (!ok) {
            continue;
        }
        const quint64 utime = fields.at(11).toULongLong(&ok);
        if (!ok) {
            continue;
        }
        const quint64 stime = fields.at(12).toULongLong(&ok);
        if (!ok) {
            continue;
        }
        const quint64 threads = fields.at(17).toULongLong(&ok);
        if (!ok) {
            continue;
        }
        const quint64 starttime = fields.at(19).toULongLong(&ok);
        if (!ok) {
            continue;
        }
        const quint64 rssPages = fields.at(21).toULongLong(&ok);
        if (!ok) {
            continue;
        }
        // Display name only: argv[0]'s basename, never arguments. Falls back
        // to comm (kernel threads and permission-denied cmdlines).
        QString name = comm;
        QFile cmdline(QStringLiteral("/proc/%1/cmdline").arg(pid));
        if (cmdline.open(QIODevice::ReadOnly)) {
            const QByteArray argv0 = cmdline.readAll().split('\0').value(0);
            const int slash = argv0.lastIndexOf('/');
            const QByteArray base = slash >= 0 ? argv0.mid(slash + 1) : argv0;
            if (!base.isEmpty()) {
                name = QString::fromLocal8Bit(base);
            }
        }
        if (name.isEmpty()) {
            continue;
        }
        ProcessInfo info;
        info.pid = pid;
        info.ppid = static_cast<quint32>(ppid);
        info.startToken = starttime;
        info.cpuTimeMs = (utime + stime) * 1000ULL / static_cast<quint64>(hz);
        info.startWallMs =
            bootMs > 0 ? bootMs + static_cast<qint64>(starttime) * 1000 / hz : 0;
        info.name = name;
        info.rssBytes = rssPages * static_cast<quint64>(pageSize);
        info.threads = static_cast<int>(threads);
        if (const auto percent = state.cpuTracker.update(
                pid, starttime, (utime + stime) * 1000ULL / static_cast<quint64>(hz), wallMs)) {
            info.cpuPercent = *percent / cpuDivisor;
        }
        snapshot.processes.append(info);
    }
}

void readSystemInfo(MetricsSnapshot &snapshot)
{
    CpuTopology topology;
    if (parseCpuinfoTopology(readFile("/proc/cpuinfo"), topology) && topology.logicalCores > 0) {
        snapshot.systemInfo.cpu.model = QString::fromLocal8Bit(topology.model);
        snapshot.systemInfo.cpu.logical = static_cast<quint32>(topology.logicalCores);
        snapshot.systemInfo.cpu.physical = static_cast<quint32>(topology.physicalCores);
        QString topo;
        if (topology.packages > 0) {
            topo = QStringLiteral("%1 package%2")
                       .arg(topology.packages)
                       .arg(topology.packages == 1 ? QString() : QStringLiteral("s"));
        }
        if (topology.cacheL3Bytes > 0) {
            topo += topo.isEmpty()
                ? QStringLiteral("L3 %1").arg(formatBytes(topology.cacheL3Bytes))
                : QStringLiteral(" · L3 %1").arg(formatBytes(topology.cacheL3Bytes));
        }
        snapshot.systemInfo.cpu.topology = topo;
    }
    bool upOk = false;
    const double upSeconds = readFile("/proc/uptime").split(' ').value(0).toDouble(&upOk);
    if (upOk && upSeconds > 0) {
        snapshot.uptimeSeconds = static_cast<quint64>(upSeconds);
        snapshot.bootWallMs =
            QDateTime::currentMSecsSinceEpoch() - static_cast<qint64>(upSeconds * 1000.0);
    }
    QDir pciDir(QStringLiteral("/sys/bus/pci/devices"));
    const QStringList devices = pciDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &device : devices) {
        const QString base = pciDir.filePath(device) + QLatin1Char('/');
        const QString pciClass = QString::fromLatin1(readFile(base + QStringLiteral("class")).trimmed());
        if (pciClass != QStringLiteral("0x030000") && pciClass != QStringLiteral("0x030200")) {
            continue;
        }
        const QString vendor = QString::fromLatin1(readFile(base + QStringLiteral("vendor")).trimmed());
        const QString dev = QString::fromLatin1(readFile(base + QStringLiteral("device")).trimmed());
        if (vendor.isEmpty() || dev.isEmpty()) {
            continue;
        }
        const auto hex = [](const QString &value) {
            return (value.startsWith(QStringLiteral("0x")) ? value.mid(2) : value).toUpper();
        };
        GpuInfo gpu;
        gpu.name = QStringLiteral("PCI %1:%2").arg(hex(vendor), hex(dev));
        const QString subVendor =
            QString::fromLatin1(readFile(base + QStringLiteral("subsystem_vendor")).trimmed());
        const QString subDevice =
            QString::fromLatin1(readFile(base + QStringLiteral("subsystem_device")).trimmed());
        if (!subVendor.isEmpty() && !subDevice.isEmpty()) {
            gpu.detail =
                QStringLiteral("Subsystem %1:%2").arg(hex(subVendor), hex(subDevice));
        }
        snapshot.systemInfo.gpus.append(gpu);
    }
}

void readConnections(MetricsSnapshot &snapshot)
{
    QVector<ProcNetConnection> rows;
    parseProcNet(readFile("/proc/net/tcp"), QStringLiteral("TCP"), rows);
    parseProcNet(readFile("/proc/net/tcp6"), QStringLiteral("TCP"), rows);
    parseProcNet(readFile("/proc/net/udp"), QStringLiteral("UDP"), rows);
    parseProcNet(readFile("/proc/net/udp6"), QStringLiteral("UDP"), rows);
    QHash<quint64, quint32> pidByInode;
    const QStringList pids =
        QDir(QStringLiteral("/proc")).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &entry : pids) {
        bool pidOk = false;
        const uint pid = entry.toUInt(&pidOk);
        if (!pidOk || pid == 0) {
            continue;
        }
        const QString fdDir = QStringLiteral("/proc/%1/fd").arg(pid);
        const QStringList fds =
            QDir(fdDir).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System);
        for (const QString &fd : fds) {
            const QByteArray link =
                QStringLiteral("%1/%2").arg(fdDir, fd).toLocal8Bit();
            char target[128];
            const ssize_t length = ::readlink(link.constData(), target, sizeof(target) - 1);
            if (length <= 0) {
                continue;
            }
            const QByteArray targetBytes(target, length);
            if (!targetBytes.startsWith("socket:[") || !targetBytes.endsWith(']')) {
                continue;
            }
            bool numOk = false;
            const quint64 inode =
                targetBytes.mid(8, targetBytes.size() - 9).toULongLong(&numOk);
            if (numOk && !pidByInode.contains(inode)) {
                pidByInode.insert(inode, pid);
            }
        }
    }
    QVector<ConnectionInfo> out;
    out.reserve(rows.size());
    for (const ProcNetConnection &row : rows) {
        ConnectionInfo info;
        info.protocol = row.protocol;
        info.localAddress = row.localAddress;
        info.localPort = row.localPort;
        info.remoteAddress = row.remoteAddress;
        info.remotePort = row.remotePort;
        info.state = row.state;
        info.pid = pidByInode.value(row.inode, 0);
        out.append(info);
    }
    snapshot.connections = out;
}

void readFrequency(MetricsSnapshot &snapshot)
{
    CpuFreq freq;
    if (!parseCpuinfoMHz(readFile("/proc/cpuinfo"), freq) || freq.cores == 0) {
        const QString reason = QStringLiteral("Cannot read processor speeds");
        snapshot.frequency.averageMHz = Reading::unavailable(reason);
        snapshot.frequency.maxMHz = Reading::unavailable(reason);
        return;
    }
    QString detail = QStringLiteral("%1 logical processors").arg(freq.cores);
    const QByteArray driver =
        readFile("/sys/devices/system/cpu/cpu0/cpufreq/scaling_driver").trimmed();
    if (!driver.isEmpty()) {
        detail += QStringLiteral(" · %1").arg(QString::fromLocal8Bit(driver));
    }
    bool maxOk = false;
    const quint64 maxKhz = readFile("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq")
                               .trimmed()
                               .toULongLong(&maxOk);
    if (maxOk && maxKhz > 0) {
        detail += QStringLiteral(" · cpu0 max %1").arg(formatMHz(maxKhz / 1000.0));
    }
    snapshot.frequency.coresSampled = freq.cores;
    snapshot.frequency.averageMHz = Reading::available(freq.averageMHz, detail);
    snapshot.frequency.maxMHz = Reading::available(freq.maxMHz, QStringLiteral("Fastest core"));
}

void readBattery(MetricsSnapshot &snapshot)
{
    const QStringList entries = QDir(QStringLiteral("/sys/class/power_supply"))
                                    .entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    QString bat;
    for (const QString &entry : entries) {
        if (entry.startsWith(QStringLiteral("BAT"))) {
            bat = entry;
            break;
        }
    }
    if (bat.isEmpty()) {
        snapshot.power.batteryPercent = Reading::unavailable(QStringLiteral("No battery"));
        snapshot.power.batteryState = QStringLiteral("No battery");
        return;
    }
    const QString base = QStringLiteral("/sys/class/power_supply/%1/").arg(bat);
    bool ok = false;
    const int capacity = readFile(base + QStringLiteral("capacity")).trimmed().toInt(&ok);
    const QString status =
        QString::fromLocal8Bit(readFile(base + QStringLiteral("status")).trimmed());
    if (!status.isEmpty() && status != QStringLiteral("Unknown")) {
        snapshot.power.batteryState =
            status == QStringLiteral("Full") ? QStringLiteral("Fully charged") : status;
    }
    if (!ok || capacity < 0 || capacity > 100) {
        snapshot.power.batteryPercent =
            Reading::unavailable(QStringLiteral("Battery level unknown"));
        return;
    }
    snapshot.power.batteryPercent = Reading::available(
        capacity,
        snapshot.power.batteryState.isEmpty() ? QStringLiteral("Battery")
                                              : snapshot.power.batteryState);
}

static QVector<UserInfo> enumerateUsersLinux(QString &error)
{
    QVector<UserInfo> out;
    const QByteArray contents = readFile("/etc/passwd");
    if (contents.isEmpty()) {
        error = QStringLiteral("Cannot read /etc/passwd");
        return out;
    }
    QVector<PasswdUser> parsed;
    parsePasswdUsers(contents, parsed);
    if (parsed.isEmpty()) {
        error = QStringLiteral("No users parsed from /etc/passwd");
        return out;
    }
    for (const PasswdUser &user : parsed) {
        out.append(userInfoFromAccount(user.name, user.uid, user.gecos, user.home, user.shell));
    }
    return out;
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
    state.usersCache = enumerateUsersLinux(error);
    state.usersErrorCache = error;
    state.usersEnumMs = now;
    snapshot.users = state.usersCache;
    snapshot.usersError = state.usersErrorCache;
}

struct SystemctlResult
{
    bool started = false;
    int exitCode = -1;
    QByteArray output;
};

static SystemctlResult runSystemctl(const QStringList &args)
{
    SystemctlResult result;
    QProcess process;
    process.setProgram(QStringLiteral("systemctl"));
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
    const SystemctlResult units =
        runSystemctl({QStringLiteral("list-units"),
                      QStringLiteral("--type=service"),
                      QStringLiteral("--all"),
                      QStringLiteral("--full"),
                      QStringLiteral("--plain"),
                      QStringLiteral("--no-legend"),
                      QStringLiteral("--no-pager")});
    const SystemctlResult files =
        runSystemctl({QStringLiteral("list-unit-files"),
                      QStringLiteral("--type=service"),
                      QStringLiteral("--full"),
                      QStringLiteral("--no-legend"),
                      QStringLiteral("--no-pager")});
    if (!units.started || !files.started) {
        error = QStringLiteral("systemctl not available");
    } else if (units.exitCode != 0) {
        error = QStringLiteral("systemctl list-units failed (exit %1)").arg(units.exitCode);
    } else if (files.exitCode != 0) {
        error = QStringLiteral("systemctl list-unit-files failed (exit %1)")
                    .arg(files.exitCode);
    } else {
        QVector<SystemdUnit> parsedUnits;
        QVector<SystemdUnitFile> parsedFiles;
        parseSystemctlUnits(units.output, parsedUnits);
        parseSystemctlUnitFiles(files.output, parsedFiles);
        out = joinSystemdServices(parsedUnits, parsedFiles);
    }
    state.servicesCache = out;
    state.servicesErrorCache = error;
    state.servicesEnumMs = now;
    snapshot.services = out;
    snapshot.servicesError = error;
}

struct PkgQueryResult
{
    bool started = false;
    int exitCode = -1;
    QByteArray output;
};

static PkgQueryResult runPkgQuery(const QString &program, const QStringList &args)
{
    PkgQueryResult result;
    QProcess process;
    process.setProgram(program);
    process.setArguments(args);
    process.start();
    if (!process.waitForStarted(5000)) {
        return result;
    }
    result.started = true;
    if (!process.waitForFinished(15000)) {
        process.kill();
        process.waitForFinished(2000);
        return result;
    }
    result.exitCode = process.exitCode();
    result.output = process.readAllStandardOutput();
    return result;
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
    // No shell involved, so the format strings carry no quotes: both tools
    // interpret backslash escapes themselves.
    const PkgQueryResult dpkg = runPkgQuery(
        QStringLiteral("dpkg-query"),
        {QStringLiteral("-W"),
         QStringLiteral("-f=${binary:Package}\\t${Version}\\t${Installed-Size}\\t${Maintainer}")});
    if (!dpkg.started) {
        const PkgQueryResult rpm = runPkgQuery(
            QStringLiteral("rpm"),
            {QStringLiteral("-qa"),
             QStringLiteral("--queryformat=%{NAME}\\t%{VERSION}-%{RELEASE}\\t%{SIZE}\\t%{PACKAGER}\\n")});
        if (!rpm.started) {
            error = QStringLiteral("No supported package manager (dpkg/rpm) found");
        } else if (rpm.exitCode != 0) {
            error = QStringLiteral("rpm query failed (exit %1)").arg(rpm.exitCode);
        } else {
            parseRpmQuery(rpm.output, out);
        }
    } else if (dpkg.exitCode != 0) {
        error = QStringLiteral("dpkg-query failed (exit %1)").arg(dpkg.exitCode);
    } else {
        parseDpkgQuery(dpkg.output, out);
    }
    if (error.isEmpty() && out.isEmpty()) {
        error = QStringLiteral("No packages found");
    }
    state.appsCache = out;
    state.appsErrorCache = error;
    state.appsEnumMs = now;
    snapshot.apps = out;
    snapshot.appsError = error;
}

void readCoresLinux(PlatformState &state, MetricsSnapshot &snapshot)
{
    QVector<CpuTimes> current;
    if (!parseProcStatCores(readFile(QStringLiteral("/proc/stat")), current)) {
        snapshot.cores.append(CoreLoad{
            QStringLiteral("CPU"),
            Reading::unavailable(QStringLiteral("Cannot read per-CPU lines from /proc/stat"))});
        return;
    }

    // Compare against the previous sample's count, not the vector being filled.
    const int coreCount = current.size();
    snapshot.cores.reserve(coreCount);
    for (int index = 0; index < coreCount; ++index) {
        const QString label = QStringLiteral("CPU %1").arg(index);
        if (!state.hasCoreCpu || state.coreCpu.size() != coreCount) {
            snapshot.cores.append(
                CoreLoad{label, Reading::pending(QStringLiteral("Collecting first CPU delta"))});
            continue;
        }
        const CpuTimes &previous = state.coreCpu.at(index);
        const CpuTimes &now = current.at(index);
        if (now.total() < previous.total() || now.idleTotal() < previous.idleTotal()) {
            snapshot.cores.append(
                CoreLoad{label, Reading::unavailable(QStringLiteral("CPU counters reset"))});
            continue;
        }
        const quint64 total = now.total() - previous.total();
        const quint64 idle = now.idleTotal() - previous.idleTotal();
        const auto percent = total > 0 && idle <= total
            ? percentage(total - idle, total)
            : std::nullopt;
        snapshot.cores.append(
            CoreLoad{label,
                     percent ? Reading::available(*percent)
                             : Reading::unavailable(QStringLiteral("Core did not advance"))});
    }
    state.coreCpu = current;
    state.hasCoreCpu = true;
}

void readThermalLinux(MetricsSnapshot &snapshot)
{
    const QDir base(QStringLiteral("/sys/class/thermal"));
    const QStringList zones = base.entryList({QStringLiteral("thermal_zone*")}, QDir::Dirs);
    double hottest = 0.0;
    QString hottestType;
    int usable = 0;
    for (const QString &zone : zones) {
        const QString dir = base.filePath(zone);
        bool ok = false;
        const double milli = QString::fromLatin1(readFile(dir + QStringLiteral("/temp")))
                                 .trimmed()
                                 .toDouble(&ok);
        if (!ok) {
            continue;
        }
        const double celsius = milli / 1000.0;
        if (celsius <= -40.0 || celsius >= 150.0) {
            continue;
        }
        const QString type = QString::fromLatin1(readFile(dir + QStringLiteral("/type"))).trimmed();
        if (usable == 0 || celsius > hottest) {
            hottest = celsius;
            hottestType = type;
        }
        ++usable;
    }
    snapshot.thermal.cpuDieC = usable == 0
        ? Reading::unavailable(QStringLiteral("No readable thermal zones"))
        : Reading::available(hottest,
                             QStringLiteral("Hottest of %1 zones%2")
                                 .arg(usable)
                                 .arg(hottestType.isEmpty()
                                          ? QString()
                                          : QStringLiteral(" · %1").arg(hottestType)));
}

void readGpuLinux(MetricsSnapshot &snapshot)
{
    const QDir drm(QStringLiteral("/sys/class/drm"));
    const QStringList cards = drm.entryList({QStringLiteral("card[0-9]*")}, QDir::Dirs);
    double busiest = -1.0;
    int usable = 0;
    for (const QString &card : cards) {
        // Present for amdgpu and i915; other drivers expose no busy counter.
        bool ok = false;
        const double percent =
            QString::fromLatin1(readFile(drm.filePath(card)
                                         + QStringLiteral("/device/gpu_busy_percent")))
                .trimmed()
                .toDouble(&ok);
        if (!ok || percent < 0.0 || percent > 100.0) {
            continue;
        }
        busiest = usable == 0 ? percent : qMax(busiest, percent);
        ++usable;
    }
    snapshot.gpu.utilization = usable == 0
        ? Reading::unavailable(
              QStringLiteral("No gpu_busy_percent (needs amdgpu or i915)"))
        : Reading::available(qBound(0.0, busiest, 100.0),
                             QStringLiteral("Busiest of %1 DRM cards").arg(usable));
}

void readDiskIoLinux(PlatformState &state, MetricsSnapshot &snapshot, double elapsedSeconds)
{
    quint64 readBytes = 0;
    quint64 writeBytes = 0;
    if (!parseDiskStats(readFile("/proc/diskstats"), readBytes, writeBytes)) {
        snapshot.diskReadPerSecond =
            Reading::unavailable(QStringLiteral("Cannot read /proc/diskstats"));
        snapshot.diskWritePerSecond =
            Reading::unavailable(QStringLiteral("Cannot read /proc/diskstats"));
        return;
    }
    const auto rate = [elapsedSeconds](quint64 current, quint64 previous) -> Reading {
        if (elapsedSeconds <= 0.0 || current < previous) {
            return Reading::unavailable(QStringLiteral("Disk counters did not advance"));
        }
        return Reading::available(static_cast<double>(current - previous) / elapsedSeconds,
                                  QStringLiteral("Whole-disk totals"));
    };
    if (!state.hasDisk) {
        snapshot.diskReadPerSecond =
            Reading::pending(QStringLiteral("Collecting first disk sample"));
        snapshot.diskWritePerSecond =
            Reading::pending(QStringLiteral("Collecting first disk sample"));
    } else {
        snapshot.diskReadPerSecond = rate(readBytes, state.diskReadBytes);
        snapshot.diskWritePerSecond = rate(writeBytes, state.diskWriteBytes);
    }
    state.diskReadBytes = readBytes;
    state.diskWriteBytes = writeBytes;
    state.hasDisk = true;
}

MetricsSnapshot samplePlatform(PlatformState &state, double elapsedSeconds)
{
    MetricsSnapshot snapshot;

    const QByteArray stat = readFile(QStringLiteral("/proc/stat"));
    CpuTimes times;
    if (parseProcStat(stat, times)) {
        if (state.hasCpu) {
            if (times.total() >= state.cpu.total() && times.idleTotal() >= state.cpu.idleTotal()) {
                const quint64 total = times.total() - state.cpu.total();
                const quint64 idle = times.idleTotal() - state.cpu.idleTotal();
                const auto percent = total > 0 && idle <= total
                    ? percentage(total - idle, total)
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
        state.cpu = times;
        state.hasCpu = true;
    } else {
        snapshot.cpuPercent = Reading::unavailable(QStringLiteral("Cannot read /proc/stat"));
    }

    readDiskIoLinux(state, snapshot, elapsedSeconds);

    ProcPressure pressure;
    if (parseProcPressure(stat, pressure)) {
        const quint32 cpus = static_cast<quint32>(qMax(1, QThread::idealThreadCount()));
        quint64 processCount = 0;
        const QStringList entries = QDir(QStringLiteral("/proc"))
                                        .entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &entry : entries) {
            bool ok = false;
            entry.toUInt(&ok);
            if (ok) {
                ++processCount;
            }
        }

        snapshot.logicalCpus = cpus;
        snapshot.runnableCount = pressure.running;
        snapshot.processCount = processCount;
        QString detail = QStringLiteral("%1 runnable threads / %2 CPUs")
                             .arg(pressure.running)
                             .arg(cpus);
        if (processCount > 0) {
            detail += QStringLiteral(" · %1 processes").arg(processCount);
        } else {
            detail += QStringLiteral(" · process count unavailable");
        }
        snapshot.processPressure = Reading::available(
            static_cast<double>(pressure.running) / static_cast<double>(cpus), detail);
    } else {
        snapshot.processPressure =
            Reading::unavailable(QStringLiteral("Cannot read /proc/stat process counters"));
    }

    const QByteArray meminfo = readFile("/proc/meminfo");
    MemInfo memory;
    if (parseMeminfo(meminfo, memory)) {
        const quint64 used = memory.totalBytes >= memory.availableBytes
            ? memory.totalBytes - memory.availableBytes
            : 0;
        snapshot.memoryTotalBytes = memory.totalBytes;
        snapshot.memoryUsedBytes = used;
        const auto percent = percentage(used, memory.totalBytes);
        snapshot.memoryPercent = percent
            ? Reading::available(
                  *percent,
                  QStringLiteral("%1 of %2").arg(formatBytes(used), formatBytes(memory.totalBytes)))
            : Reading::unavailable(QStringLiteral("Memory counters report no capacity"));
        // Documented /proc/meminfo mapping (see docs/MAC_PROVIDERS.md §12):
        // wired ~= unreclaimable slab + kernel stacks + page tables,
        // app = anonymous + shared memory, cached = file cache + buffers +
        // reclaimable slab, compressed = zswap pool (0 when not reported).
        snapshot.memoryTaxonomy = finalizeTaxonomy(
            memory.unreclaimableBytes + memory.kernelStackBytes + memory.pageTablesBytes,
            memory.zswappedBytes,
            memory.anonBytes + memory.shmemBytes,
            memory.cachedBytes + memory.buffersBytes + memory.reclaimableBytes,
            memory.swapTotalBytes >= memory.swapFreeBytes
                ? memory.swapTotalBytes - memory.swapFreeBytes
                : 0,
            memory.totalBytes);
        snapshot.systemInfo.swapTotal = memory.swapTotalBytes >= memory.swapFreeBytes
            ? memory.swapTotalBytes - memory.swapFreeBytes
            : 0;
    } else {
        snapshot.memoryPercent = Reading::unavailable(QStringLiteral("Cannot read /proc/meminfo"));
    }

    const QByteArray psi = readFile("/proc/pressure/memory");
    if (const auto avg10 = parsePressureSomeAvg10(psi)) {
        const double index = qBound(0.0, *avg10, 100.0);
        snapshot.pressureLevel = levelForIndex(index);
        snapshot.memoryPressureIndex = Reading::available(
            index,
            QStringLiteral("PSI memory some avg10 %1").arg(index, 0, 'f', 2));
    } else {
        snapshot.memoryPressureIndex =
            Reading::unavailable(QStringLiteral("PSI unavailable (kernel < 4.20 or disabled)"));
    }

    markMacOnlyUnavailable(snapshot);
    readCoresLinux(state, snapshot);
    readThermalLinux(snapshot);
    readGpuLinux(snapshot);
    readProcesses(state, snapshot);
    readFrequency(snapshot);
    readBattery(snapshot);
    readSystemInfo(snapshot);
    readStartup(state, snapshot);
    readConnections(snapshot);
    readUsers(state, snapshot);
    readServices(state, snapshot);
    readInstalledApps(state, snapshot);

    readStorage(snapshot);

    const QByteArray netdev = readFile("/proc/net/dev");
    NetCounters network;
    if (parseNetDev(netdev, network)) {
        snapshot.networkDownTotalBytes = network.receiveBytes;
        snapshot.networkUpTotalBytes = network.transmitBytes;

        if (state.hasNetwork) {
            const auto down = counterRate(network.receiveBytes, state.networkReceive, elapsedSeconds);
            const auto up = counterRate(network.transmitBytes, state.networkTransmit, elapsedSeconds);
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
        state.networkReceive = network.receiveBytes;
        state.networkTransmit = network.transmitBytes;
        state.hasNetwork = true;
    } else {
        const QString reason = QStringLiteral("Cannot read /proc/net/dev");
        snapshot.networkDownPerSecond = Reading::unavailable(reason);
        snapshot.networkUpPerSecond = Reading::unavailable(reason);
    }

    return snapshot;
}

} // namespace tmog::detail
