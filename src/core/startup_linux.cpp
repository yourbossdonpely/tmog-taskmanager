#include "core/startup_actions.h"
#include "core/audit.h"

#include <QDir>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>

namespace tmog {

namespace {

QString userAutostartDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
        + QStringLiteral("/autostart");
}

QString systemAutostartDir()
{
    return QStringLiteral("/etc/xdg/autostart");
}

void enumerateDir(const QString &dir,
                  const QString &scope,
                  const QString &location,
                  QVector<StartupEntry> &out)
{
    const QStringList files =
        QDir(dir).entryList({QStringLiteral("*.desktop")}, QDir::Files);
    for (const QString &file : files) {
        const QString path = dir + QLatin1Char('/') + file;
        QSettings entry(path, QSettings::IniFormat);
        if (entry.value(QStringLiteral("Desktop Entry/Type"), QStringLiteral("Application"))
                .toString()
            != QStringLiteral("Application")) {
            continue;
        }
        const QString name = entry.value(QStringLiteral("Desktop Entry/Name")).toString();
        StartupEntry item;
        item.id = QStringLiteral("xdg:") + path;
        item.name = name.isEmpty() ? file : name;
        item.command = entry.value(QStringLiteral("Desktop Entry/Exec")).toString();
        item.location = location;
        item.scope = scope;
        item.state = entry.value(QStringLiteral("Desktop Entry/Hidden"), false).toBool()
            ? StartupState::Disabled
            : StartupState::Enabled;
        out.append(item);
    }
}

QString baseNameOf(const QString &id)
{
    return id.mid(id.lastIndexOf(QLatin1Char('/')) + 1);
}

} // namespace

namespace detail {

QVector<StartupEntry> enumerateStartupLinux()
{
    QVector<StartupEntry> userEntries;
    QVector<StartupEntry> systemEntries;
    enumerateDir(
        userAutostartDir(), QStringLiteral("User"), QStringLiteral("~/.config/autostart"), userEntries);
    enumerateDir(
        systemAutostartDir(), QStringLiteral("Machine"), QStringLiteral("/etc/xdg/autostart"), systemEntries);
    QVector<StartupEntry> entries;
    QSet<QString> shadowed;
    for (const StartupEntry &entry : userEntries) {
        shadowed.insert(baseNameOf(entry.id));
    }
    for (const StartupEntry &entry : systemEntries) {
        if (!shadowed.contains(baseNameOf(entry.id))) {
            entries.append(entry);
        }
    }
    for (const StartupEntry &entry : userEntries) {
        entries.append(entry);
    }
    return entries;
}

} // namespace detail

static ActionResult setStartupEnabledImpl(const QString &id, bool enabled)
{
    if (!id.startsWith(QStringLiteral("xdg:"))) {
        return {false, QStringLiteral("Unknown startup entry.")};
    }
    const QString path = id.mid(4);
    const QString userDir = userAutostartDir();
    const bool isUser = path.startsWith(userDir + QLatin1Char('/'));
    QString target = path;
    if (!isUser) {
        const QString overridePath =
            userDir + QLatin1Char('/') + path.mid(path.lastIndexOf(QLatin1Char('/')) + 1);
        QSettings system(path, QSettings::IniFormat);
        const bool systemHidden =
            system.value(QStringLiteral("Desktop Entry/Hidden"), false).toBool();
        if (enabled && !systemHidden) {
            QFile::remove(overridePath);
            return {true, QStringLiteral("Enabled.")};
        }
        if (!QDir().mkpath(userDir)) {
            return {false, QStringLiteral("Could not write an autostart override.")};
        }
        if (!QFile::exists(overridePath) && !QFile::copy(path, overridePath)) {
            return {false, QStringLiteral("Could not write an autostart override.")};
        }
        target = overridePath;
    }
    QSettings entry(target, QSettings::IniFormat);
    entry.setValue(QStringLiteral("Desktop Entry/Hidden"), !enabled);
    entry.sync();
    if (entry.status() != QSettings::NoError) {
        return {false, QStringLiteral("Could not write the autostart entry (requires elevation?).")};
    }
    return {true, enabled ? QStringLiteral("Enabled.") : QStringLiteral("Disabled.")};
}

ActionResult setStartupEnabled(const QString &id, bool enabled)
{
    const ActionResult result = setStartupEnabledImpl(id, enabled);
    auditRecord(QStringLiteral("startup.set"), id, result.ok, result.message);
    return result;
}

} // namespace tmog
