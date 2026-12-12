#pragma once

#include "core/metrics.h"

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QVector>

#include <optional>

namespace tmog {

struct CpuTimes
{
    quint64 user = 0;
    quint64 nice = 0;
    quint64 system = 0;
    quint64 idle = 0;
    quint64 iowait = 0;
    quint64 irq = 0;
    quint64 softirq = 0;
    quint64 steal = 0;

    quint64 total() const;
    quint64 idleTotal() const;
    quint64 busy() const;
};

struct MemInfo
{
    quint64 totalBytes = 0;
    quint64 availableBytes = 0;
    quint64 anonBytes = 0;
    quint64 shmemBytes = 0;
    quint64 cachedBytes = 0;
    quint64 buffersBytes = 0;
    quint64 reclaimableBytes = 0;
    quint64 unreclaimableBytes = 0;
    quint64 kernelStackBytes = 0;
    quint64 pageTablesBytes = 0;
    quint64 zswappedBytes = 0;
    quint64 swapTotalBytes = 0;
    quint64 swapFreeBytes = 0;
};

struct NetCounters
{
    quint64 receiveBytes = 0;
    quint64 transmitBytes = 0;
};

struct ProcPressure
{
    quint64 running = 0;
    quint64 blocked = 0;
};

bool parseProcStat(const QByteArray &contents, CpuTimes &out);
// One entry per "cpu0", "cpu1", … line, in file order. Aggregate "cpu" is skipped.
bool parseProcStatCores(const QByteArray &contents, QVector<CpuTimes> &out);
bool parseMeminfo(const QByteArray &contents, MemInfo &out);
std::optional<double> parsePressureSomeAvg10(const QByteArray &contents);

struct CpuFreq
{
    double averageMHz = 0.0;
    double maxMHz = 0.0;
    quint64 cores = 0;
    QByteArray model;
};

bool parseCpuinfoMHz(const QByteArray &contents, CpuFreq &out);

struct CpuTopology
{
    quint64 packages = 0;
    quint64 physicalCores = 0;
    quint64 logicalCores = 0;
    quint64 cacheL3Bytes = 0;
    QByteArray model;
};

bool parseCpuinfoTopology(const QByteArray &contents, CpuTopology &out);

QString formatIpv4Address(quint32 networkOrder);
QString formatIpv4AddressFromWire(quint32 wireBytes);
QString formatIpv6Address(const QByteArray &bytes);

struct ProcNetConnection
{
    QString protocol; // "TCP" / "UDP"
    QString localAddress;
    quint16 localPort = 0;
    QString remoteAddress;
    quint16 remotePort = 0;
    QString state;
    quint64 inode = 0;
};

void parseProcNet(const QByteArray &contents,
                  const QString &protocol,
                  QVector<ProcNetConnection> &out);
bool parseNetDev(const QByteArray &contents, NetCounters &out);
// Whole-disk sector totals (partitions, loop and ram devices excluded),
// converted to bytes (512-byte sectors).
bool parseDiskStats(const QByteArray &contents, quint64 &readBytes, quint64 &writeBytes);
bool parseProcPressure(const QByteArray &contents, ProcPressure &out);

struct PasswdUser
{
    QString name;
    quint32 uid = 0;
    quint32 gid = 0;
    QString gecos;
    QString home;
    QString shell;
};

void parsePasswdUsers(const QByteArray &contents, QVector<PasswdUser> &out);
QString sessionTypeForLine(const QString &line, const QString &host);
bool shellAllowsLogin(const QString &shell);
UserInfo userInfoFromAccount(const QString &name,
                             quint32 uid,
                             const QString &gecos,
                             const QString &home,
                             const QString &shell);

struct SystemdUnit
{
    QString name;
    QString load;
    QString active;
    QString sub;
    QString description;
};

struct SystemdUnitFile
{
    QString name;
    QString state;
};

void parseSystemctlUnits(const QByteArray &contents, QVector<SystemdUnit> &out);
void parseSystemctlUnitFiles(const QByteArray &contents, QVector<SystemdUnitFile> &out);
QString systemdStartupName(const QString &state);
QVector<ServiceInfo> joinSystemdServices(const QVector<SystemdUnit> &units,
                                         const QVector<SystemdUnitFile> &files);

struct LaunchdJob
{
    QString label;
    qint64 pid = -1;
    int status = 0;
};

struct LaunchdPlist
{
    QString label;
    QString path;
    bool runAtLoad = false;
    bool keepAlive = false;
};

void parseLaunchctlList(const QByteArray &contents, QVector<LaunchdJob> &out);
QHash<QString, bool> parsePrintDisabled(const QByteArray &contents);
QVector<ServiceInfo> joinLaunchdServices(const QVector<LaunchdJob> &jobs,
                                         const QHash<QString, bool> &disabled,
                                         const QVector<LaunchdPlist> &plists);

QString formatInstallDate(const QString &yyyymmdd);
void parseDpkgQuery(const QByteArray &contents, QVector<InstalledApp> &out);
void parseRpmQuery(const QByteArray &contents, QVector<InstalledApp> &out);

struct MacBundle
{
    QString path;
    QString name;
    QString version;
};

QHash<QString, quint64> parseDuSizes(const QByteArray &contents);
QVector<InstalledApp> joinMacApps(const QVector<MacBundle> &bundles,
                                  const QHash<QString, quint64> &sizesKb);

} // namespace tmog
