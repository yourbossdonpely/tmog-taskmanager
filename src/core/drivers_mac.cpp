#include "core/drivers.h"
#include "core/drivers_parse.h"
#include "core/metrics.h"

#include <QProcess>
#include <QStringList>

#include <algorithm>

namespace tmog {

namespace {

struct ToolOutput
{
    QByteArray output;
    bool ran = false;
};

ToolOutput runTool(const QString &program, const QStringList &arguments)
{
    ToolOutput result;
    QProcess process;
    process.setProgram(program);
    process.setArguments(arguments);
    process.start();
    if (!process.waitForStarted(5000)) {
        return result;
    }
    if (!process.waitForFinished(20000)) {
        process.kill();
        process.waitForFinished(2000);
    }
    result.ran = process.exitStatus() == QProcess::NormalExit;
    result.output = process.readAllStandardOutput();
    return result;
}

} // namespace

QVector<DriverInfo> enumerateDrivers(QString &error)
{
    QVector<DriverInfo> out;
    // kmutil replaced kextstat on macOS 11; kextstat still answers on older
    // systems, so both are tried and the first non-empty table wins.
    ToolOutput table = runTool(QStringLiteral("kmutil"),
                               {QStringLiteral("showloaded"), QStringLiteral("--list-only")});
    if (!table.ran || table.output.trimmed().isEmpty()) {
        table = runTool(QStringLiteral("kextstat"), {});
    }
    if (!table.ran || table.output.trimmed().isEmpty()) {
        error = QStringLiteral("Could not read the loaded kernel extensions "
                               "(kmutil and kextstat are both unavailable)");
        return out;
    }

    const QVector<KextRow> rows = parseKextTable(table.output);
    out.reserve(rows.size());
    for (const KextRow &row : rows) {
        DriverInfo info;
        info.name = row.name;
        const qsizetype dot = row.name.lastIndexOf(QLatin1Char('.'));
        info.displayName = dot > 0 ? row.name.mid(dot + 1) : row.name;
        info.version = row.version;
        info.state = QStringLiteral("Loaded");
        info.startType = QStringLiteral("Kernel extension");
        QString detail = QStringLiteral("%1 · %2 references").arg(formatBytes(row.sizeBytes)).arg(row.refCount);
        if (row.wired) {
            detail += QStringLiteral(" · wired");
        }
        if (!row.uuid.isEmpty()) {
            detail += QStringLiteral(" · %1").arg(row.uuid);
        }
        info.detail = detail;
        out.append(info);
    }

    std::sort(out.begin(), out.end(), [](const DriverInfo &a, const DriverInfo &b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    if (out.isEmpty()) {
        error = QStringLiteral("No kernel extensions reported");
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
