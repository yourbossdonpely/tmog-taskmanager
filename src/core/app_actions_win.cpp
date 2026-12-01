#include "core/app_actions.h"
#include "core/audit.h"

#include <QProcess>

namespace tmog {

ActionResult uninstallApp(const QString &name, const QString &token)
{
    ActionResult result{false, QStringLiteral("No application selected.")};
    if (!name.isEmpty()) {
        if (!token.startsWith(QStringLiteral("win:")) || token.size() <= 4) {
            result = {false,
                      QStringLiteral("Cannot uninstall: no uninstaller registered.")};
        } else {
            const QStringList parts = QProcess::splitCommand(token.mid(4));
            if (parts.isEmpty()) {
                result = {false,
                          QStringLiteral("Cannot uninstall: malformed uninstall command.")};
            } else if (QProcess::startDetached(parts.first(), parts.mid(1))) {
                result = {true, QStringLiteral("Uninstaller launched.")};
            } else {
                result = {false, QStringLiteral("Could not launch the uninstaller.")};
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
