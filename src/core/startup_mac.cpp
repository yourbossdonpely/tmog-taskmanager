#include "core/startup_actions.h"
#include "core/audit.h"

#include <QDir>
#include <QProcess>
#include <QSettings>
#include <QStringList>

#include <unistd.h>

namespace tmog {

namespace {

QString userAgentsDir()
{
    return QDir::homePath() + QStringLiteral("/Library/LaunchAgents");
}

void enumerateDir(const QString &dir, const QString &scope, QVector<StartupEntry> &out)
{
    const QStringList files = QDir(dir).entryList({QStringLiteral("*.plist")}, QDir::Files);
    for (const QString &file : files) {
        const QString path = dir + QLatin1Char('/') + file;
        QSettings plist(path, QSettings::NativeFormat);
        const QString label = plist.value(QStringLiteral("Label")).toString();
        if (label.isEmpty()) {
            continue;
        }
        QString command = plist.value(QStringLiteral("Program")).toString();
        if (command.isEmpty()) {
            const QStringList args = plist.value(QStringLiteral("ProgramArguments")).toStringList();
            if (!args.isEmpty()) {
                command = args.first();
            }
        }
        const bool disabled = plist.value(QStringLiteral("Disabled"), false).toBool();
        const bool runAtLoad = plist.value(QStringLiteral("RunAtLoad"), false).toBool();
        const bool keepAlive = !plist.value(QStringLiteral("KeepAlive")).isNull();
        StartupEntry entry;
        entry.id = QStringLiteral("launchd:%1:%2")
                       .arg(scope == QStringLiteral("User") ? QStringLiteral("user")
                                                            : QStringLiteral("machine"),
                            label);
        entry.name = label;
        entry.command = command;
        entry.location = dir;
        entry.scope = scope;
        entry.state = (disabled || (!runAtLoad && !keepAlive)) ? StartupState::Disabled
                                                              : StartupState::Enabled;
        out.append(entry);
    }
}

QString launchdPath(const QString &label)
{
    const QStringList dirs = {userAgentsDir(),
                              QStringLiteral("/Library/LaunchAgents"),
                              QStringLiteral("/Library/LaunchDaemons")};
    for (const QString &dir : dirs) {
        const QStringList files = QDir(dir).entryList({QStringLiteral("*.plist")}, QDir::Files);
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

} // namespace

namespace detail {

QVector<StartupEntry> enumerateStartupMac()
{
    QVector<StartupEntry> entries;
    enumerateDir(userAgentsDir(), QStringLiteral("User"), entries);
    enumerateDir(QStringLiteral("/Library/LaunchAgents"), QStringLiteral("Machine"), entries);
    enumerateDir(QStringLiteral("/Library/LaunchDaemons"), QStringLiteral("Machine"), entries);
    return entries;
}

} // namespace detail

static ActionResult setStartupEnabledImpl(const QString &id, bool enabled)
{
    const QStringList parts = id.split(QLatin1Char(':'));
    if (parts.size() != 3 || parts[0] != QStringLiteral("launchd")
        || (parts[1] != QStringLiteral("user") && parts[1] != QStringLiteral("machine"))) {
        return {false, QStringLiteral("Unknown startup entry.")};
    }
    if (parts[1] != QStringLiteral("user")) {
        return {false, QStringLiteral("System launchd entries require elevation.")};
    }
    const QString path = launchdPath(parts[2]);
    if (path.isEmpty() || !path.startsWith(userAgentsDir() + QLatin1Char('/'))) {
        return {false, QStringLiteral("Property list no longer exists.")};
    }
    QSettings plist(path, QSettings::NativeFormat);
    if (enabled) {
        plist.remove(QStringLiteral("Disabled"));
    } else {
        plist.setValue(QStringLiteral("Disabled"), true);
    }
    plist.sync();
    if (plist.status() != QSettings::NoError) {
        return {false, QStringLiteral("Could not write the property list.")};
    }
    const QString domain = QStringLiteral("gui/%1").arg(::getuid());
    const QStringList args = enabled ? QStringList{QStringLiteral("bootstrap"), domain, path}
                                     : QStringList{QStringLiteral("bootout"), domain, parts[2]};
    QProcess::execute(QStringLiteral("launchctl"), args);
    return {true, enabled ? QStringLiteral("Enabled.") : QStringLiteral("Disabled.")};
}

ActionResult setStartupEnabled(const QString &id, bool enabled)
{
    const ActionResult result = setStartupEnabledImpl(id, enabled);
    auditRecord(QStringLiteral("startup.set"), id, result.ok, result.message);
    return result;
}

} // namespace tmog
