#include "core/drivers.h"
#include "core/drivers_parse.h"
#include "core/metrics.h"

#include <QFile>
#include <QStringList>

#include <algorithm>

namespace tmog {

namespace {

QByteArray readText(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return file.readAll();
}

} // namespace

QVector<DriverInfo> enumerateDrivers(QString &error)
{
    QVector<DriverInfo> out;
    const QByteArray modules = readText(QStringLiteral("/proc/modules"));
    if (modules.isEmpty()) {
        error = QStringLiteral("Could not read /proc/modules");
        return out;
    }

    const QVector<ProcModuleRow> rows = parseProcModules(modules);
    out.reserve(rows.size());
    for (const ProcModuleRow &row : rows) {
        DriverInfo info;
        info.name = row.name;
        info.displayName = row.name;
        info.state = row.state.isEmpty() ? QStringLiteral("Loaded") : row.state;
        info.startType = QStringLiteral("Kernel module");
        const QString version =
            QString::fromLatin1(readText(QStringLiteral("/sys/module/%1/version").arg(row.name)))
                .trimmed();
        if (!version.isEmpty()) {
            info.version = version;
        }
        const QString srcVersion =
            QString::fromLatin1(readText(QStringLiteral("/sys/module/%1/srcversion").arg(row.name)))
                .trimmed();
        QString detail = QStringLiteral("%1 · %2 references").arg(formatBytes(row.sizeBytes)).arg(row.refCount);
        if (row.dependencies != QStringLiteral("-") && !row.dependencies.isEmpty()) {
            detail += QStringLiteral(" · depends on %1").arg(row.dependencies);
        }
        if (!srcVersion.isEmpty()) {
            detail += QStringLiteral(" · srcversion %1").arg(srcVersion);
        }
        info.detail = detail;
        // Kernel modules are signed by the distribution, but the running kernel
        // does not expose a per-module verdict here, so it stays explicit.
        info.signature = QStringLiteral("Not reported");
        out.append(info);
    }

    std::sort(out.begin(), out.end(), [](const DriverInfo &a, const DriverInfo &b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    if (out.isEmpty()) {
        error = QStringLiteral("No kernel modules reported");
    }
    return out;
}

QVector<PnpDeviceInfo> enumeratePnpDevices(QString &error)
{
    error = QStringLiteral("PnP device inventory is only available on Windows.");
    return {};
}

QVector<WuDriverOffer> queryWuDriverOffers(QString &error)
{
    error = QStringLiteral("The Windows Update driver check is only available on Windows.");
    return {};
}

DriverBackupResult backupDriverPackage(const QString &infName,
                                       const QString &destDir,
                                       QString &error)
{
    Q_UNUSED(infName);
    Q_UNUSED(destDir);
    error = QStringLiteral("Driver backup is only available on Windows.");
    return {};
}

} // namespace tmog
