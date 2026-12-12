#include "core/metrics_parse.h"

#include <QList>

namespace tmog {

quint64 CpuTimes::total() const
{
    return user + nice + system + idle + iowait + irq + softirq + steal;
}

quint64 CpuTimes::idleTotal() const
{
    return idle + iowait;
}

quint64 CpuTimes::busy() const
{
    return total() - idleTotal();
}

namespace {

QList<QByteArray> fields(const QByteArray &line)
{
    QList<QByteArray> result;
    for (const QByteArray &field : line.simplified().split(' ')) {
        if (!field.isEmpty()) {
            result.append(field);
        }
    }
    return result;
}

bool numberAt(const QList<QByteArray> &values, int index, quint64 &out)
{
    if (index < 0 || index >= values.size()) {
        return false;
    }
    bool ok = false;
    const quint64 value = values.at(index).toULongLong(&ok);
    if (!ok) {
        return false;
    }
    out = value;
    return true;
}

} // namespace

bool parseProcStat(const QByteArray &contents, CpuTimes &out)
{
    for (const QByteArray &line : contents.split('\n')) {
        if (!line.startsWith("cpu ")) {
            continue;
        }

        const QList<QByteArray> values = fields(line);
        CpuTimes parsed;
        if (!numberAt(values, 1, parsed.user)
            || !numberAt(values, 2, parsed.nice)
            || !numberAt(values, 3, parsed.system)
            || !numberAt(values, 4, parsed.idle)) {
            return false;
        }
        numberAt(values, 5, parsed.iowait);
        numberAt(values, 6, parsed.irq);
        numberAt(values, 7, parsed.softirq);
        numberAt(values, 8, parsed.steal);
        out = parsed;
        return out.total() > 0;
    }
    return false;
}

bool parseProcStatCores(const QByteArray &contents, QVector<CpuTimes> &out)
{
    QVector<CpuTimes> parsed;
    for (const QByteArray &line : contents.split('\n')) {
        // Only numbered per-CPU lines; "cpu " is the aggregate.
        if (!line.startsWith("cpu") || line.size() < 4 || line.at(3) < '0' || line.at(3) > '9') {
            continue;
        }
        const QList<QByteArray> values = fields(line);
        CpuTimes core;
        if (!numberAt(values, 1, core.user)
            || !numberAt(values, 2, core.nice)
            || !numberAt(values, 3, core.system)
            || !numberAt(values, 4, core.idle)) {
            return false;
        }
        numberAt(values, 5, core.iowait);
        numberAt(values, 6, core.irq);
        numberAt(values, 7, core.softirq);
        numberAt(values, 8, core.steal);
        parsed.append(core);
    }
    if (parsed.isEmpty()) {
        return false;
    }
    out = parsed;
    return true;
}

bool parseMeminfo(const QByteArray &contents, MemInfo &out)
{
    quint64 totalKb = 0;
    quint64 availableKb = 0;
    quint64 freeKb = 0;
    quint64 buffersKb = 0;
    quint64 cachedKb = 0;
    quint64 anonKb = 0;
    quint64 shmemKb = 0;
    quint64 reclaimableKb = 0;
    quint64 unreclaimableKb = 0;
    quint64 kernelStackKb = 0;
    quint64 pageTablesKb = 0;
    quint64 zswappedKb = 0;
    quint64 swapTotalKb = 0;
    quint64 swapFreeKb = 0;

    for (const QByteArray &line : contents.split('\n')) {
        const QList<QByteArray> values = fields(line);
        if (values.size() < 2) {
            continue;
        }
        bool ok = false;
        const quint64 value = values.at(1).toULongLong(&ok);
        if (!ok) {
            continue;
        }
        const QByteArray key = values.at(0).chopped(1);
        if (key == "MemTotal") {
            totalKb = value;
        } else if (key == "MemAvailable") {
            availableKb = value;
        } else if (key == "MemFree") {
            freeKb = value;
        } else if (key == "Buffers") {
            buffersKb = value;
        } else if (key == "Cached") {
            cachedKb = value;
        } else if (key == "AnonPages") {
            anonKb = value;
        } else if (key == "Shmem") {
            shmemKb = value;
        } else if (key == "SReclaimable") {
            reclaimableKb = value;
        } else if (key == "SUnreclaim") {
            unreclaimableKb = value;
        } else if (key == "KernelStack") {
            kernelStackKb = value;
        } else if (key == "PageTables") {
            pageTablesKb = value;
        } else if (key == "Zswapped") {
            zswappedKb = value;
        } else if (key == "SwapTotal") {
            swapTotalKb = value;
        } else if (key == "SwapFree") {
            swapFreeKb = value;
        }
    }

    if (totalKb == 0) {
        return false;
    }
    if (availableKb == 0) {
        availableKb = freeKb + buffersKb + cachedKb;
    }

    MemInfo parsed;
    parsed.totalBytes = totalKb * 1024ULL;
    parsed.availableBytes = qMin(availableKb, totalKb) * 1024ULL;
    parsed.anonBytes = anonKb * 1024ULL;
    parsed.shmemBytes = shmemKb * 1024ULL;
    parsed.cachedBytes = cachedKb * 1024ULL;
    parsed.buffersBytes = buffersKb * 1024ULL;
    parsed.reclaimableBytes = reclaimableKb * 1024ULL;
    parsed.unreclaimableBytes = unreclaimableKb * 1024ULL;
    parsed.kernelStackBytes = kernelStackKb * 1024ULL;
    parsed.pageTablesBytes = pageTablesKb * 1024ULL;
    parsed.zswappedBytes = zswappedKb * 1024ULL;
    parsed.swapTotalBytes = swapTotalKb * 1024ULL;
    parsed.swapFreeBytes = swapFreeKb * 1024ULL;
    out = parsed;
    return out.totalBytes > 0;
}

bool parseProcPressure(const QByteArray &contents, ProcPressure &out)
{
    ProcPressure parsed;
    bool found = false;

    for (const QByteArray &line : contents.split('\n')) {
        const QList<QByteArray> values = fields(line);
        if (values.size() < 2) {
            continue;
        }
        if (values.at(0) == "procs_running") {
            if (!numberAt(values, 1, parsed.running)) {
                return false;
            }
            found = true;
        } else if (values.at(0) == "procs_blocked") {
            if (!numberAt(values, 1, parsed.blocked)) {
                return false;
            }
            found = true;
        }
    }

    out = parsed;
    return found;
}

bool parseNetDev(const QByteArray &contents, NetCounters &out)
{
    NetCounters parsed;
    int interfaces = 0;

    const QList<QByteArray> lines = contents.split('\n');
    for (int index = 2; index < lines.size(); ++index) {
        const QByteArray &line = lines.at(index);
        const int colon = line.indexOf(':');
        if (colon < 0) {
            continue;
        }
        const QByteArray name = line.left(colon).trimmed();
        if (name.isEmpty() || name == "lo") {
            continue;
        }

        const QList<QByteArray> values = fields(line.mid(colon + 1));
        quint64 receive = 0;
        quint64 transmit = 0;
        if (!numberAt(values, 0, receive) || !numberAt(values, 8, transmit)) {
            continue;
        }
        parsed.receiveBytes += receive;
        parsed.transmitBytes += transmit;
        ++interfaces;
    }

    out = parsed;
    return interfaces > 0;
}

namespace {

// Whole disks only: partitions (sda1, nvme0n1p2, mmcblk0p1) and loop/ram
// devices would double-count sectors already reported by their parent disk.
bool isWholeDiskName(const QString &name)
{
    if (name.startsWith(QStringLiteral("loop")) || name.startsWith(QStringLiteral("ram"))) {
        return false;
    }
    const auto partitionSuffix = [&name](bool nvmeStyle) {
        const int p = name.lastIndexOf(QLatin1Char('p'));
        if (p <= 0 || p + 1 >= name.size() || !name.at(p - 1).isDigit()) {
            return false;
        }
        for (int i = p + 1; i < name.size(); ++i) {
            if (!name.at(i).isDigit()) {
                return false;
            }
        }
        return nvmeStyle;
    };
    if (name.startsWith(QStringLiteral("nvme")) || name.startsWith(QStringLiteral("mmcblk"))) {
        return !partitionSuffix(true);
    }
    int end = name.size();
    while (end > 0 && name.at(end - 1).isDigit()) {
        --end;
    }
    if (end == name.size()) {
        return true;
    }
    const QString stem = name.left(end);
    bool letters = !stem.isEmpty();
    for (const QChar c : stem) {
        letters = letters && c.isLetter();
    }
    const bool scsiStyle = stem.startsWith(QStringLiteral("sd"))
        || stem.startsWith(QStringLiteral("hd")) || stem.startsWith(QStringLiteral("vd"))
        || stem.startsWith(QStringLiteral("xvd"));
    return !(letters && scsiStyle);
}

} // namespace

bool parseDiskStats(const QByteArray &contents, quint64 &readBytes, quint64 &writeBytes)
{
    quint64 parsedRead = 0;
    quint64 parsedWrite = 0;
    bool found = false;
    for (const QByteArray &line : contents.split('\n')) {
        const QList<QByteArray> values = fields(line);
        if (values.size() < 10) {
            continue;
        }
        const QString name = QString::fromLatin1(values.at(2));
        if (!isWholeDiskName(name)) {
            continue;
        }
        quint64 sectorsRead = 0;
        quint64 sectorsWritten = 0;
        if (!numberAt(values, 5, sectorsRead) || !numberAt(values, 9, sectorsWritten)) {
            continue;
        }
        found = true;
        parsedRead += sectorsRead * 512ULL;
        parsedWrite += sectorsWritten * 512ULL;
    }
    readBytes = parsedRead;
    writeBytes = parsedWrite;
    return found;
}

std::optional<double> parsePressureSomeAvg10(const QByteArray &contents)
{
    for (const QByteArray &line : contents.split('\n')) {
        if (!line.startsWith("some ")) {
            continue;
        }
        const int at = line.indexOf("avg10=");
        if (at < 0) {
            return std::nullopt;
        }
        bool ok = false;
        const double value = line.mid(at + 6).split(' ').value(0).toDouble(&ok);
        if (!ok) {
            return std::nullopt;
        }
        return value;
    }
    return std::nullopt;
}

bool parseCpuinfoTopology(const QByteArray &contents, CpuTopology &out)
{
    CpuTopology parsed;
    QList<QPair<quint64, quint64>> seen;
    quint64 currentPhysical = 0;
    quint64 currentCore = 0;
    bool haveIds = false;
    bool inBlock = false;
    const auto commit = [&]() {
        if (!inBlock) {
            return;
        }
        inBlock = false;
        ++parsed.logicalCores;
        if (haveIds) {
            const QPair<quint64, quint64> key(currentPhysical, currentCore);
            if (!seen.contains(key)) {
                seen.append(key);
            }
        }
        haveIds = false;
    };
    for (const QByteArray &line : contents.split('\n')) {
        if (line.startsWith("processor")) {
            commit();
            inBlock = true;
        } else if (line.startsWith("physical id")) {
            bool ok = false;
            const quint64 value = line.mid(line.indexOf(':') + 1).trimmed().toULongLong(&ok);
            if (ok) {
                currentPhysical = value;
            }
        } else if (line.startsWith("core id")) {
            bool ok = false;
            const quint64 value = line.mid(line.indexOf(':') + 1).trimmed().toULongLong(&ok);
            if (ok) {
                currentCore = value;
                haveIds = true;
            }
        } else if (line.startsWith("cache size") && parsed.cacheL3Bytes == 0) {
            bool ok = false;
            const quint64 kb =
                line.mid(line.indexOf(':') + 1).trimmed().split(' ').value(0).toULongLong(&ok);
            if (ok) {
                parsed.cacheL3Bytes = kb * 1024ULL;
            }
        } else if (line.startsWith("model name") && parsed.model.isEmpty()) {
            const int colon = line.indexOf(':');
            if (colon >= 0) {
                parsed.model = line.mid(colon + 1).trimmed();
            }
        }
    }
    commit();
    if (parsed.logicalCores == 0) {
        return false;
    }
    QList<quint64> packages;
    for (const auto &pair : seen) {
        if (!packages.contains(pair.first)) {
            packages.append(pair.first);
        }
    }
    parsed.packages = static_cast<quint64>(packages.size());
    parsed.physicalCores = static_cast<quint64>(seen.size());
    out = parsed;
    return true;
}

bool parseCpuinfoMHz(const QByteArray &contents, CpuFreq &out)
{
    CpuFreq parsed;
    double total = 0.0;
    for (const QByteArray &line : contents.split('\n')) {
        if (line.startsWith("cpu MHz")) {
            const int colon = line.indexOf(':');
            if (colon < 0) {
                continue;
            }
            bool ok = false;
            const double mhz = line.mid(colon + 1).trimmed().toDouble(&ok);
            if (!ok) {
                continue;
            }
            total += mhz;
            ++parsed.cores;
            parsed.maxMHz = qMax(parsed.maxMHz, mhz);
        } else if (line.startsWith("model name") && parsed.model.isEmpty()) {
            const int colon = line.indexOf(':');
            if (colon >= 0) {
                parsed.model = line.mid(colon + 1).trimmed();
            }
        }
    }
    if (parsed.cores == 0) {
        return false;
    }
    parsed.averageMHz = total / static_cast<double>(parsed.cores);
    out = parsed;
    return true;
}

QString formatIpv4Address(quint32 networkOrder)
{
    return QStringLiteral("%1.%2.%3.%4")
        .arg((networkOrder >> 24) & 0xff)
        .arg((networkOrder >> 16) & 0xff)
        .arg((networkOrder >> 8) & 0xff)
        .arg(networkOrder & 0xff);
}

QString formatIpv4AddressFromWire(quint32 wireBytes)
{
    // wireBytes holds the four address bytes in memory order (as read from a
    // socket table DWORD or a sockaddr field); swap to host integer order so
    // 0x0100007F renders as 127.0.0.1 on little-endian machines.
    const quint32 swapped = ((wireBytes & 0xffu) << 24) | ((wireBytes & 0xff00u) << 8)
        | ((wireBytes & 0xff0000u) >> 8) | ((wireBytes & 0xff000000u) >> 24);
    return formatIpv4Address(swapped);
}

QString formatIpv6Address(const QByteArray &bytes)
{
    if (bytes.size() < 16) {
        return QStringLiteral("—");
    }
    const auto *raw = reinterpret_cast<const uint8_t *>(bytes.constData());
    QStringList parts;
    for (int i = 0; i < 16; i += 2) {
        parts.append(QString::number((raw[i] << 8) | raw[i + 1], 16));
    }
    return parts.join(QLatin1Char(':'));
}

namespace {

bool splitSocketAddress(const QByteArray &field, QByteArray &ipHex, quint16 &port)
{
    const int colon = field.indexOf(':');
    if (colon < 0) {
        return false;
    }
    bool ok = false;
    const uint value = field.mid(colon + 1).toUInt(&ok, 16);
    if (!ok || value > 0xffff) {
        return false;
    }
    ipHex = field.left(colon);
    port = static_cast<quint16>(value);
    return true;
}

QString decodeProcNetAddress(const QByteArray &ipHex, bool &isZero)
{
    isZero = true;
    for (char c : ipHex) {
        if (c != '0') {
            isZero = false;
            break;
        }
    }
    if (ipHex.size() == 8) {
        bool ok = false;
        const uint32_t word = ipHex.toUInt(&ok, 16);
        if (!ok) {
            return {};
        }
        const uint8_t b[4] = {
            static_cast<uint8_t>(word & 0xff),
            static_cast<uint8_t>((word >> 8) & 0xff),
            static_cast<uint8_t>((word >> 16) & 0xff),
            static_cast<uint8_t>((word >> 24) & 0xff),
        };
        return formatIpv4Address(
            (uint32_t(b[0]) << 24) | (uint32_t(b[1]) << 16) | (uint32_t(b[2]) << 8) | b[3]);
    }
    if (ipHex.size() == 32) {
        QByteArray bytes;
        bytes.reserve(16);
        for (int group = 0; group < 4; ++group) {
            bool ok = false;
            const uint32_t word = ipHex.mid(group * 8, 8).toUInt(&ok, 16);
            if (!ok) {
                return {};
            }
            bytes.append(static_cast<char>(word & 0xff));
            bytes.append(static_cast<char>((word >> 8) & 0xff));
            bytes.append(static_cast<char>((word >> 16) & 0xff));
            bytes.append(static_cast<char>((word >> 24) & 0xff));
        }
        return formatIpv6Address(bytes);
    }
    return {};
}

QString linuxTcpStateName(const QByteArray &code)
{
    if (code == "01") {
        return QStringLiteral("ESTABLISHED");
    }
    if (code == "02") {
        return QStringLiteral("SYN_SENT");
    }
    if (code == "03") {
        return QStringLiteral("SYN_RECEIVED");
    }
    if (code == "04") {
        return QStringLiteral("FIN_WAIT1");
    }
    if (code == "05") {
        return QStringLiteral("FIN_WAIT2");
    }
    if (code == "06") {
        return QStringLiteral("TIME_WAIT");
    }
    if (code == "07") {
        return QStringLiteral("CLOSE");
    }
    if (code == "08") {
        return QStringLiteral("CLOSE_WAIT");
    }
    if (code == "09") {
        return QStringLiteral("LAST_ACK");
    }
    if (code == "0A") {
        return QStringLiteral("LISTEN");
    }
    if (code == "0B") {
        return QStringLiteral("CLOSING");
    }
    return QStringLiteral("0x") + QString::fromLatin1(code);
}

} // namespace

void parseProcNet(const QByteArray &contents, const QString &protocol, QVector<ProcNetConnection> &out)
{
    const bool isTcp = protocol == QStringLiteral("TCP");
    for (const QByteArray &line : contents.split('\n')) {
        if (line.isEmpty() || line.startsWith("sl")) {
            continue;
        }
        const QList<QByteArray> fields = line.split(' ');
        QList<QByteArray> tokens;
        for (const QByteArray &field : fields) {
            if (!field.isEmpty()) {
                tokens.append(field);
            }
        }
        if (tokens.size() < 10) {
            continue;
        }
        QByteArray localHex;
        quint16 localPort = 0;
        QByteArray remoteHex;
        quint16 remotePort = 0;
        if (!splitSocketAddress(tokens.at(1), localHex, localPort)
            || !splitSocketAddress(tokens.at(2), remoteHex, remotePort)) {
            continue;
        }
        bool localZero = false;
        bool remoteZero = false;
        const QString local = decodeProcNetAddress(localHex, localZero);
        const QString remote = decodeProcNetAddress(remoteHex, remoteZero);
        if (local.isEmpty()) {
            continue;
        }
        bool ok = false;
        const quint64 inode = tokens.at(9).toULongLong(&ok);
        if (!ok) {
            continue;
        }
        ProcNetConnection row;
        row.protocol = protocol;
        row.localAddress = local;
        row.localPort = localPort;
        if (!remote.isEmpty() && !(remoteZero && remotePort == 0)) {
            row.remoteAddress = remote;
            row.remotePort = remotePort;
        }
        row.state = isTcp ? linuxTcpStateName(tokens.at(3)) : QString();
        row.inode = inode;
        out.append(row);
    }
}

void parsePasswdUsers(const QByteArray &contents, QVector<PasswdUser> &out)
{
    for (const QByteArray &line : contents.split('\n')) {
        const QByteArray trimmed = line.trimmed();
        if (trimmed.isEmpty() || trimmed.startsWith('#')) {
            continue;
        }
        const QList<QByteArray> fields = trimmed.split(':');
        if (fields.size() < 7) {
            continue;
        }
        bool uidOk = false;
        bool gidOk = false;
        const quint32 uid = fields.at(2).toUInt(&uidOk);
        const quint32 gid = fields.at(3).toUInt(&gidOk);
        if (!uidOk || !gidOk) {
            continue;
        }
        PasswdUser user;
        user.name = QString::fromLocal8Bit(fields.at(0));
        user.uid = uid;
        user.gid = gid;
        user.gecos = QString::fromLocal8Bit(fields.at(4));
        user.home = QString::fromLocal8Bit(fields.at(5));
        user.shell = QString::fromLocal8Bit(fields.at(6));
        if (user.name.isEmpty()) {
            continue;
        }
        out.append(user);
    }
}

QString sessionTypeForLine(const QString &line, const QString &host)
{
    if (line == QStringLiteral("console")) {
        return QStringLiteral("Console");
    }
    // macOS sshd/terminal lines look like ttys000; check before the tty* rule.
    if (line.startsWith(QStringLiteral("ttys")) || line.startsWith(QStringLiteral("pts/"))) {
        return host.isEmpty() ? QStringLiteral("Terminal") : QStringLiteral("SSH");
    }
    if (line.startsWith(QStringLiteral("tty"))) {
        return QStringLiteral("Console");
    }
    if (line.startsWith(QLatin1Char(':'))) {
        return QStringLiteral("Graphical");
    }
    return host.isEmpty() ? QStringLiteral("Other") : QStringLiteral("Remote");
}

bool shellAllowsLogin(const QString &shell)
{
    if (shell.isEmpty()) {
        return false;
    }
    const QString base = shell.mid(shell.lastIndexOf(QLatin1Char('/')) + 1).toLower();
    return base != QStringLiteral("false") && base != QStringLiteral("nologin")
        && base != QStringLiteral("sync") && base != QStringLiteral("shutdown")
        && base != QStringLiteral("halt");
}

UserInfo userInfoFromAccount(const QString &name,
                             quint32 uid,
                             const QString &gecos,
                             const QString &home,
                             const QString &shell)
{
    UserInfo info;
    info.name = name;
    info.fullName = gecos.section(QLatin1Char(','), 0, 0).trimmed();
    info.idText = QString::number(uid);
    info.idSort = static_cast<qint64>(uid);
    const bool login = shellAllowsLogin(shell);
    info.status = login ? QStringLiteral("Login") : QStringLiteral("No login");
    info.statusRank = login ? 1 : 0;
    if (!shell.isEmpty() && !home.isEmpty()) {
        info.detail = shell + QStringLiteral(" · ") + home;
    } else {
        info.detail = shell + home;
    }
    return info;
}

void parseSystemctlUnits(const QByteArray &contents, QVector<SystemdUnit> &out)
{
    for (const QByteArray &line : contents.split('\n')) {
        QByteArray trimmed = line.trimmed();
        trimmed.replace('\t', ' ');
        if (trimmed.isEmpty()) {
            continue;
        }
        QList<QByteArray> tokens;
        for (const QByteArray &field : trimmed.split(' ')) {
            if (!field.isEmpty()) {
                tokens.append(field);
            }
        }
        if (tokens.size() < 4) {
            continue;
        }
        SystemdUnit unit;
        unit.name = QString::fromLocal8Bit(tokens.at(0));
        unit.load = QString::fromLocal8Bit(tokens.at(1));
        unit.active = QString::fromLocal8Bit(tokens.at(2));
        unit.sub = QString::fromLocal8Bit(tokens.at(3));
        QStringList rest;
        for (int i = 4; i < tokens.size(); ++i) {
            rest.append(QString::fromLocal8Bit(tokens.at(i)));
        }
        unit.description = rest.join(QLatin1Char(' '));
        out.append(unit);
    }
}

void parseSystemctlUnitFiles(const QByteArray &contents, QVector<SystemdUnitFile> &out)
{
    for (const QByteArray &line : contents.split('\n')) {
        QByteArray trimmed = line.trimmed();
        trimmed.replace('\t', ' ');
        if (trimmed.isEmpty()) {
            continue;
        }
        QList<QByteArray> tokens;
        for (const QByteArray &field : trimmed.split(' ')) {
            if (!field.isEmpty()) {
                tokens.append(field);
            }
        }
        if (tokens.size() < 2) {
            continue;
        }
        SystemdUnitFile file;
        file.name = QString::fromLocal8Bit(tokens.at(0));
        file.state = QString::fromLocal8Bit(tokens.at(1));
        out.append(file);
    }
}

QString systemdStartupName(const QString &state)
{
    if (state == QStringLiteral("enabled")) {
        return QStringLiteral("Enabled");
    }
    if (state == QStringLiteral("enabled-runtime")) {
        return QStringLiteral("Enabled (runtime)");
    }
    if (state == QStringLiteral("linked")) {
        return QStringLiteral("Linked");
    }
    if (state == QStringLiteral("linked-runtime")) {
        return QStringLiteral("Linked (runtime)");
    }
    if (state == QStringLiteral("alias")) {
        return QStringLiteral("Alias");
    }
    if (state == QStringLiteral("static")) {
        return QStringLiteral("Static");
    }
    if (state == QStringLiteral("disabled")) {
        return QStringLiteral("Disabled");
    }
    if (state == QStringLiteral("indirect")) {
        return QStringLiteral("Indirect");
    }
    if (state == QStringLiteral("generated")) {
        return QStringLiteral("Generated");
    }
    if (state == QStringLiteral("transient")) {
        return QStringLiteral("Transient");
    }
    if (state == QStringLiteral("masked")) {
        return QStringLiteral("Masked");
    }
    if (state == QStringLiteral("masked-runtime")) {
        return QStringLiteral("Masked (runtime)");
    }
    if (state == QStringLiteral("bad")) {
        return QStringLiteral("Bad");
    }
    if (state.isEmpty()) {
        return QStringLiteral("Unknown");
    }
    return state.mid(0, 1).toUpper() + state.mid(1);
}

namespace {

QString capitalizeState(const QString &state)
{
    if (state.isEmpty()) {
        return QStringLiteral("Unknown");
    }
    return state.mid(0, 1).toUpper() + state.mid(1);
}

} // namespace

QVector<ServiceInfo> joinSystemdServices(const QVector<SystemdUnit> &units,
                                         const QVector<SystemdUnitFile> &files)
{
    QHash<QString, QString> startupByName;
    for (const SystemdUnitFile &file : files) {
        startupByName.insert(file.name, systemdStartupName(file.state));
    }
    QVector<ServiceInfo> out;
    QHash<QString, bool> seen;
    for (const SystemdUnit &unit : units) {
        ServiceInfo info;
        info.name = unit.name;
        info.displayName = unit.description.isEmpty() ? unit.name : unit.description;
        info.state = capitalizeState(unit.active);
        info.startup = startupByName.value(unit.name, QStringLiteral("Unknown"));
        info.detail = unit.sub;
        info.running = unit.active == QStringLiteral("active");
        info.transitional = unit.active == QStringLiteral("activating")
            || unit.active == QStringLiteral("deactivating");
        seen.insert(unit.name, true);
        out.append(info);
    }
    for (const SystemdUnitFile &file : files) {
        if (seen.contains(file.name)) {
            continue;
        }
        ServiceInfo info;
        info.name = file.name;
        info.displayName = file.name;
        info.state = QStringLiteral("Inactive");
        info.startup = systemdStartupName(file.state);
        out.append(info);
    }
    return out;
}

void parseLaunchctlList(const QByteArray &contents, QVector<LaunchdJob> &out)
{
    for (const QByteArray &line : contents.split('\n')) {
        QByteArray trimmed = line.trimmed();
        trimmed.replace('\t', ' ');
        if (trimmed.isEmpty() || trimmed.startsWith("PID")) {
            continue;
        }
        QList<QByteArray> tokens;
        for (const QByteArray &field : trimmed.split(' ')) {
            if (!field.isEmpty()) {
                tokens.append(field);
            }
        }
        if (tokens.size() < 3) {
            continue;
        }
        LaunchdJob job;
        if (tokens.at(0) == "-") {
            job.pid = -1;
        } else {
            bool ok = false;
            job.pid = static_cast<qint64>(tokens.at(0).toLongLong(&ok));
            if (!ok) {
                continue;
            }
        }
        if (tokens.at(1) == "-") {
            job.status = 0;
        } else {
            bool ok = false;
            job.status = tokens.at(1).toInt(&ok);
            if (!ok) {
                continue;
            }
        }
        job.label = QString::fromLocal8Bit(tokens.at(2));
        if (job.label.isEmpty()) {
            continue;
        }
        out.append(job);
    }
}

QHash<QString, bool> parsePrintDisabled(const QByteArray &contents)
{
    QHash<QString, bool> out;
    for (const QByteArray &line : contents.split('\n')) {
        const QByteArray trimmed = line.trimmed();
        const int first = trimmed.indexOf('"');
        if (first < 0) {
            continue;
        }
        const int second = trimmed.indexOf('"', first + 1);
        if (second <= first + 1) {
            continue;
        }
        const QString label =
            QString::fromLocal8Bit(trimmed.mid(first + 1, second - first - 1));
        const QByteArray rest = trimmed.mid(second + 1).trimmed();
        if (!rest.startsWith("=>")) {
            continue;
        }
        const QByteArray value = rest.mid(2).trimmed();
        if (value == "true") {
            out.insert(label, true);
        } else if (value == "false") {
            out.insert(label, false);
        }
    }
    return out;
}

QVector<ServiceInfo> joinLaunchdServices(const QVector<LaunchdJob> &jobs,
                                         const QHash<QString, bool> &disabled,
                                         const QVector<LaunchdPlist> &plists)
{
    QHash<QString, LaunchdJob> jobByLabel;
    for (const LaunchdJob &job : jobs) {
        jobByLabel.insert(job.label, job);
    }
    QHash<QString, LaunchdPlist> plistByLabel;
    for (const LaunchdPlist &plist : plists) {
        plistByLabel.insert(plist.label, plist);
    }
    auto build = [&](const QString &label) {
        const bool hasJob = jobByLabel.contains(label);
        const bool hasPlist = plistByLabel.contains(label);
        ServiceInfo info;
        info.name = label;
        info.displayName = label;
        if (hasJob && jobByLabel.value(label).pid >= 0) {
            info.state = QStringLiteral("Running");
            info.running = true;
        } else if (hasJob) {
            info.state = QStringLiteral("Loaded");
        } else {
            info.state = QStringLiteral("Not loaded");
        }
        if (disabled.value(label, false)) {
            info.startup = QStringLiteral("Disabled");
        } else if (hasPlist
                   && (plistByLabel.value(label).runAtLoad
                       || plistByLabel.value(label).keepAlive)) {
            info.startup = QStringLiteral("Automatic");
        } else {
            info.startup = QStringLiteral("On demand");
        }
        if (hasPlist) {
            info.detail = plistByLabel.value(label).path;
        }
        return info;
    };
    QVector<ServiceInfo> out;
    for (const LaunchdPlist &plist : plists) {
        out.append(build(plist.label));
    }
    for (const LaunchdJob &job : jobs) {
        if (!plistByLabel.contains(job.label)) {
            out.append(build(job.label));
        }
    }
    return out;
}

QString formatInstallDate(const QString &yyyymmdd)
{
    const QString text = yyyymmdd.trimmed();
    bool digits = text.size() == 8;
    for (QChar c : text) {
        digits = digits && c.isDigit();
    }
    if (!digits) {
        return text;
    }
    return QStringLiteral("%1-%2-%3").arg(text.mid(0, 4), text.mid(4, 2), text.mid(6, 2));
}

void parseDpkgQuery(const QByteArray &contents, QVector<InstalledApp> &out)
{
    for (const QByteArray &line : contents.split('\n')) {
        const QByteArray trimmed = line.trimmed();
        if (trimmed.isEmpty()) {
            continue;
        }
        const QList<QByteArray> fields = trimmed.split('\t');
        if (fields.size() < 4) {
            continue;
        }
        const QString name = QString::fromLocal8Bit(fields.at(0));
        if (name.isEmpty()) {
            continue;
        }
        InstalledApp app;
        app.name = name;
        app.version = QString::fromLocal8Bit(fields.at(1));
        bool ok = false;
        const quint64 kb = fields.at(2).toULongLong(&ok);
        if (ok) {
            app.sizeBytes = kb * 1024ULL;
            app.sizeKnown = true;
        }
        const QString maintainer = QString::fromLocal8Bit(fields.at(3));
        app.publisher = maintainer.section(QLatin1Char('<'), 0, 0).trimmed();
        if (app.publisher.isEmpty()) {
            app.publisher = maintainer;
        }
        app.location = QStringLiteral("dpkg");
        app.uninstallToken = QStringLiteral("dpkg:") + name;
        out.append(app);
    }
}

void parseRpmQuery(const QByteArray &contents, QVector<InstalledApp> &out)
{
    for (const QByteArray &line : contents.split('\n')) {
        const QByteArray trimmed = line.trimmed();
        if (trimmed.isEmpty()) {
            continue;
        }
        const QList<QByteArray> fields = trimmed.split('\t');
        if (fields.size() < 4) {
            continue;
        }
        const QString name = QString::fromLocal8Bit(fields.at(0));
        if (name.isEmpty()) {
            continue;
        }
        InstalledApp app;
        app.name = name;
        app.version = QString::fromLocal8Bit(fields.at(1));
        bool ok = false;
        app.sizeBytes = fields.at(2).toULongLong(&ok);
        app.sizeKnown = ok;
        const QString packager = QString::fromLocal8Bit(fields.at(3));
        if (packager != QStringLiteral("(none)")) {
            app.publisher = packager.section(QLatin1Char('<'), 0, 0).trimmed();
            if (app.publisher.isEmpty()) {
                app.publisher = packager;
            }
        }
        app.location = QStringLiteral("rpm");
        app.uninstallToken = QStringLiteral("rpm:") + name;
        out.append(app);
    }
}

QHash<QString, quint64> parseDuSizes(const QByteArray &contents)
{
    QHash<QString, quint64> out;
    for (const QByteArray &line : contents.split('\n')) {
        const QByteArray trimmed = line.trimmed();
        if (trimmed.isEmpty()) {
            continue;
        }
        // Split on the first tab only: bundle paths may contain spaces.
        const int tab = trimmed.indexOf('\t');
        if (tab <= 0) {
            continue;
        }
        bool ok = false;
        const quint64 kb = trimmed.left(tab).toULongLong(&ok);
        if (!ok) {
            continue;
        }
        out.insert(QString::fromLocal8Bit(trimmed.mid(tab + 1)), kb);
    }
    return out;
}

QVector<InstalledApp> joinMacApps(const QVector<MacBundle> &bundles,
                                  const QHash<QString, quint64> &sizesKb)
{
    QVector<InstalledApp> out;
    for (const MacBundle &bundle : bundles) {
        InstalledApp app;
        app.name = bundle.name;
        app.version = bundle.version;
        if (sizesKb.contains(bundle.path)) {
            app.sizeBytes = sizesKb.value(bundle.path) * 1024ULL;
            app.sizeKnown = true;
        }
        app.location = bundle.path;
        app.uninstallToken = QStringLiteral("trash:") + bundle.path;
        out.append(app);
    }
    return out;
}

} // namespace tmog
