#include "core/service_actions.h"
#include "core/audit.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QSettings>

#include <unistd.h>

namespace tmog {

namespace {

QStringList scopeDirs(bool systemScope)
{
    if (systemScope) {
        return {QStringLiteral("/System/Library/LaunchDaemons"),
                QStringLiteral("/Library/LaunchDaemons")};
    }
    return {QDir::homePath() + QStringLiteral("/Library/LaunchAgents"),
            QStringLiteral("/Library/LaunchAgents"),
            QStringLiteral("/System/Library/LaunchAgents")};
}

QString findPlistPath(const QString &label, bool systemScope)
{
    const QStringList dirs = scopeDirs(systemScope);
    for (const QString &dir : dirs) {
        const QString candidate = dir + QLatin1Char('/') + label + QStringLiteral(".plist");
        if (QFile::exists(candidate)) {
            QSettings plist(candidate, QSettings::NativeFormat);
            if (plist.value(QStringLiteral("Label")).toString() == label) {
                return candidate;
            }
        }
    }
    for (const QString &dir : dirs) {
        const QStringList files =
            QDir(dir).entryList({QStringLiteral("*.plist")}, QDir::Files);
        for (const QString &file : files) {
            const QString path = dir + QLatin1Char('/') + file;
            QSettings plist(path, QSettings::NativeFormat);
            if (plist.value(QStringLiteral("Label")).toString() == label) {
                return path;
            }
        }
    }
    return {};
}

struct LaunchctlRun
{
    bool started = false;
    int exitCode = -1;
    QString errors;
};

LaunchctlRun runCtl(const QStringList &args)
{
    LaunchctlRun result;
    QProcess process;
    process.setProgram(QStringLiteral("launchctl"));
    process.setArguments(args);
    process.start();
    if (!process.waitForStarted(5000)) {
        return result;
    }
    result.started = true;
    if (!process.waitForFinished(30000)) {
        process.kill();
        return result;
    }
    result.exitCode = process.exitCode();
    const QByteArray line = process.readAllStandardError().split('\n').value(0).trimmed();
    result.errors = line.size() > 200 ? QString::fromLocal8Bit(line.left(200)) + QStringLiteral("...")
                                      : QString::fromLocal8Bit(line);
    return result;
}

} // namespace

ActionResult performServiceAction(const QString &name, ServiceAction action)
{
    ActionResult result{false, QStringLiteral("No service selected.")};
    if (!name.isEmpty()) {
        const bool systemScope = ::geteuid() == 0;
        const QString domain = systemScope
            ? QStringLiteral("system")
            : QStringLiteral("gui/%1").arg(::getuid());
        if (action == ServiceAction::Stop) {
            const LaunchctlRun out =
                runCtl({QStringLiteral("bootout"), domain + QLatin1Char('/') + name});
            if (!out.started) {
                result = {false, QStringLiteral("launchctl not available")};
            } else if (out.exitCode == 0) {
                result = {true, QStringLiteral("Stopped.")};
            } else {
                result = {false,
                          out.errors.isEmpty()
                              ? QStringLiteral("bootout failed (exit %1).").arg(out.exitCode)
                              : out.errors};
            }
        } else {
            const QString path = findPlistPath(name, systemScope);
            if (path.isEmpty()) {
                result = {false,
                          QStringLiteral("Property list not found for '%1'.").arg(name)};
            } else if (action == ServiceAction::Start) {
                const LaunchctlRun out =
                    runCtl({QStringLiteral("bootstrap"), domain, path});
                if (!out.started) {
                    result = {false, QStringLiteral("launchctl not available")};
                } else if (out.exitCode == 0) {
                    result = {true, QStringLiteral("Started.")};
                } else {
                    result = {false,
                              out.errors.isEmpty()
                                  ? QStringLiteral("bootstrap failed (exit %1).")
                                        .arg(out.exitCode)
                                  : out.errors};
                }
            } else {
                const LaunchctlRun stopped =
                    runCtl({QStringLiteral("bootout"), domain + QLatin1Char('/') + name});
                const LaunchctlRun started =
                    runCtl({QStringLiteral("bootstrap"), domain, path});
                if (started.exitCode == 0) {
                    result = {true, QStringLiteral("Restarted.")};
                } else if (stopped.exitCode == 0) {
                    result = {false,
                              QStringLiteral("Stopped, but could not start: %1")
                                  .arg(started.errors.isEmpty()
                                           ? QStringLiteral("bootstrap failed.")
                                           : started.errors)};
                } else {
                    result = {false,
                              started.errors.isEmpty()
                                  ? QStringLiteral("Restart failed.")
                                  : started.errors};
                }
            }
        }
    }
    auditRecord(QStringLiteral("service.") + serviceActionName(action),
                name,
                result.ok,
                result.message);
    return result;
}

ServiceAccess queryServiceAccess(const QString &name)
{
    ServiceAccess access;
    if (name.isEmpty()) {
        access.reason = QStringLiteral("No service selected.");
        return access;
    }
    access.canStop = true;
    if (findPlistPath(name, ::geteuid() == 0).isEmpty()) {
        access.reason = QStringLiteral("Property list not found; cannot start.");
    } else {
        access.canStart = true;
    }
    return access;
}

} // namespace tmog
