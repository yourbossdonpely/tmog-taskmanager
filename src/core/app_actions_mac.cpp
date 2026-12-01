#include "core/app_actions.h"
#include "core/audit.h"

#include <QDateTime>
#include <QDir>
#include <QFile>

namespace tmog {

ActionResult uninstallApp(const QString &name, const QString &token)
{
    ActionResult result{false, QStringLiteral("No application selected.")};
    if (!name.isEmpty()) {
        if (!token.startsWith(QStringLiteral("trash:")) || token.size() <= 6) {
            result = {false,
                      QStringLiteral("Cannot uninstall: no uninstaller registered.")};
        } else {
            const QString path = token.mid(6);
            const QDir bundle(path);
            if (!bundle.exists()) {
                result = {false, QStringLiteral("Application no longer exists.")};
            } else {
                const QString trash =
                    QDir::homePath() + QStringLiteral("/.Trash");
                if (!QDir().mkpath(trash)) {
                    result = {false, QStringLiteral("Could not access the Trash.")};
                } else {
                    QString target =
                        trash + QLatin1Char('/') + bundle.dirName();
                    if (QFile::exists(target)) {
                        target += QLatin1Char(' ')
                            + QString::number(QDateTime::currentMSecsSinceEpoch());
                    }
                    if (QFile::rename(path, target)) {
                        result = {true, QStringLiteral("Moved to Trash.")};
                    } else {
                        result = {false,
                                  QStringLiteral("Could not move to Trash "
                                                 "(permission denied).")};
                    }
                }
            }
        }
    }
    auditRecord(QStringLiteral("app.uninstall"),
                name.isEmpty() ? token : name,
                result.ok,
                result.message);
    return result;
}

} // namespace tmog
