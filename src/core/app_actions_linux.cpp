#include "core/app_actions.h"
#include "core/audit.h"

#include <QProcess>

namespace tmog {

namespace {

bool packageInstalled(const QString &tool, const QString &package)
{
    QProcess probe;
    if (tool == QStringLiteral("dpkg")) {
        probe.setProgram(QStringLiteral("dpkg-query"));
        probe.setArguments({QStringLiteral("-W"),
                            QStringLiteral("-f=${Status}"),
                            package});
    } else {
        probe.setProgram(QStringLiteral("rpm"));
        probe.setArguments({QStringLiteral("-q"), package});
    }
    probe.start();
    return probe.waitForStarted(5000) && probe.waitForFinished(10000)
        && probe.exitCode() == 0;
}

bool sanePackageName(const QString &package)
{
    if (package.isEmpty() || package.size() > 256) {
        return false;
    }
    for (QChar c : package) {
        if (!c.isLetterOrNumber() && c != QLatin1Char('+') && c != QLatin1Char('-')
            && c != QLatin1Char('.') && c != QLatin1Char('_')
            && c != QLatin1Char(':')) {
            return false;
        }
    }
    return true;
}

} // namespace

ActionResult uninstallApp(const QString &name, const QString &token)
{
    ActionResult result{false, QStringLiteral("No application selected.")};
    QString tool;
    QString package;
    if (token.startsWith(QStringLiteral("dpkg:")) && token.size() > 5) {
        tool = QStringLiteral("dpkg");
        package = token.mid(5);
    } else if (token.startsWith(QStringLiteral("rpm:")) && token.size() > 4) {
        tool = QStringLiteral("rpm");
        package = token.mid(4);
    }
    if (!name.isEmpty() && !tool.isEmpty() && sanePackageName(package)) {
        if (!packageInstalled(tool, package)) {
            result = {false, QStringLiteral("Package is not installed.")};
        } else {
            QProcess process;
            process.setProgram(QStringLiteral("pkexec"));
            process.setArguments(tool == QStringLiteral("dpkg")
                                     ? QStringList{QStringLiteral("dpkg"),
                                                   QStringLiteral("--remove"),
                                                   QStringLiteral("--"),
                                                   package}
                                     : QStringList{QStringLiteral("rpm"),
                                                   QStringLiteral("-e"),
                                                   QStringLiteral("--"),
                                                   package});
            process.start();
            if (!process.waitForStarted(5000)) {
                result = {false,
                          QStringLiteral("Could not ask for administrator "
                                         "authentication (pkexec missing).")};
            } else if (!process.waitForFinished(120000)) {
                process.kill();
                result = {false,
                          QStringLiteral("Timed out waiting for the package manager.")};
            } else if (process.exitCode() != 0) {
                const QByteArray line =
                    process.readAllStandardError().split('\n').value(0).trimmed();
                const QString detail = line.size() > 200
                    ? QString::fromLocal8Bit(line.left(200)) + QStringLiteral("...")
                    : QString::fromLocal8Bit(line);
                result = {false,
                          detail.isEmpty() ? QStringLiteral("Removal failed.") : detail};
            } else {
                result = {true, QStringLiteral("Removed.")};
            }
        }
    } else if (!name.isEmpty()) {
        result = {false, QStringLiteral("Cannot uninstall: no uninstaller registered.")};
    }
    auditRecord(QStringLiteral("app.uninstall"),
                name.isEmpty() ? token : name,
                result.ok,
                result.message);
    return result;
}

} // namespace tmog
