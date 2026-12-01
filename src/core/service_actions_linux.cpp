#include "core/service_actions.h"
#include "core/audit.h"

#include <QProcess>

namespace tmog {

namespace {

QString firstErrorLine(const QByteArray &errors)
{
    const QByteArray line = errors.split('\n').value(0).trimmed();
    if (line.size() > 200) {
        return QString::fromLocal8Bit(line.left(200)) + QStringLiteral("...");
    }
    return QString::fromLocal8Bit(line);
}

} // namespace

ActionResult performServiceAction(const QString &name, ServiceAction action)
{
    ActionResult result{false, QStringLiteral("No service selected.")};
    if (!name.isEmpty()) {
        const QString verb = serviceActionName(action);
        QProcess process;
        process.setProgram(QStringLiteral("systemctl"));
        process.setArguments({verb, name});
        process.start();
        if (!process.waitForStarted(5000)) {
            result = {false, QStringLiteral("systemctl not available")};
        } else if (!process.waitForFinished(30000)) {
            process.kill();
            result = {false, QStringLiteral("Timed out waiting for systemctl.")};
        } else if (process.exitCode() != 0) {
            const QString detail = firstErrorLine(process.readAllStandardError());
            result = {false,
                      detail.isEmpty()
                          ? QStringLiteral("systemctl %1 failed (exit %2).")
                                .arg(verb)
                                .arg(process.exitCode())
                          : detail};
        } else {
            result = {true,
                      action == ServiceAction::Start
                          ? QStringLiteral("Started.")
                          : action == ServiceAction::Stop ? QStringLiteral("Stopped.")
                                                          : QStringLiteral("Restarted.")};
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
    // polkit decides at attempt time; nothing useful can be probed upfront.
    access.canStart = true;
    access.canStop = true;
    return access;
}

} // namespace tmog
