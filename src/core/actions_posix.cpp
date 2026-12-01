#include "core/process_actions.h"
#include "core/audit.h"

#include <QCoreApplication>
#include <QFile>

#include <cerrno>
#include <cstring>
#include <optional>
#include <signal.h>
#include <sys/resource.h>
#include <sys/types.h>
#ifdef Q_OS_MACOS
#include <sys/sysctl.h>
#endif

namespace tmog {

// Shared POSIX implementation (macOS and Linux differ only in how the start
// token is re-read). Kept in one file deliberately: the signal, priority,
// and identity logic is identical.

namespace {

std::optional<quint64> readStartToken(quint32 pid)
{
#ifdef Q_OS_MACOS
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast<int>(pid)};
    struct kinfo_proc info{};
    size_t length = sizeof(info);
    if (sysctl(mib, 4, &info, &length, nullptr, 0) != 0) {
        return std::nullopt;
    }
    return static_cast<quint64>(info.kp_proc.p_starttime.tv_sec) * 1000000ULL
        + static_cast<quint64>(info.kp_proc.p_starttime.tv_usec);
#else
    QFile file(QStringLiteral("/proc/%1/stat").arg(pid));
    if (!file.open(QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    const QByteArray stat = file.readAll();
    const int closeParen = stat.lastIndexOf(')');
    if (closeParen < 0) {
        return std::nullopt;
    }
    const QList<QByteArray> fields = stat.mid(closeParen + 2).split(' ');
    if (fields.size() < 20) {
        return std::nullopt;
    }
    bool ok = false;
    const quint64 starttime = fields.at(19).toULongLong(&ok);
    if (!ok) {
        return std::nullopt;
    }
    return starttime;
#endif
}

QString errnoMessage(int error)
{
    if (error == EPERM || error == EACCES) {
        return QStringLiteral("Access denied (requires elevation).");
    }
    if (error == ESRCH) {
        return QStringLiteral("Process no longer exists.");
    }
    return QString::fromLocal8Bit(std::strerror(error));
}

ActionResult validated(quint32 pid, quint64 startToken)
{
    if (pid == 0 || pid == static_cast<quint32>(QCoreApplication::applicationPid())) {
        return {false, QStringLiteral("Refusing to act on a system process or this app itself.")};
    }
    const auto current = readStartToken(pid);
    if (!current) {
        return {false, QStringLiteral("Process no longer exists.")};
    }
    if (*current != startToken) {
        return {false,
                QStringLiteral("PID was reused; action refused to protect the new process.")};
    }
    return {true, {}};
}

} // namespace

static ActionResult performProcessActionImpl(quint32 pid,
                                                         quint64 startToken,
                                                         ProcessAction action)
{
    const ActionResult identity = validated(pid, startToken);
    if (!identity.ok) {
        return identity;
    }
    int signal = SIGTERM;
    QString done;
    switch (action) {
    case ProcessAction::End:
        signal = SIGTERM;
        done = QStringLiteral("Termination requested.");
        break;
    case ProcessAction::ForceKill:
        signal = SIGKILL;
        done = QStringLiteral("Kill signal sent.");
        break;
    case ProcessAction::Suspend:
        signal = SIGSTOP;
        done = QStringLiteral("Suspended.");
        break;
    case ProcessAction::Resume:
        signal = SIGCONT;
        done = QStringLiteral("Resumed.");
        break;
    }
    if (::kill(static_cast<pid_t>(pid), signal) != 0) {
        return {false, errnoMessage(errno)};
    }
    return {true, done};
}

static ActionResult setProcessPriorityImpl(quint32 pid,
                                                       quint64 startToken,
                                                       ProcessPriority priority)
{
    const ActionResult identity = validated(pid, startToken);
    if (!identity.ok) {
        return identity;
    }
    int nice = 0;
    switch (priority) {
    case ProcessPriority::Low:
        nice = 10;
        break;
    case ProcessPriority::Normal:
        nice = 0;
        break;
    case ProcessPriority::High:
        nice = -10;
        break;
    }
    errno = 0;
    if (::setpriority(PRIO_PROCESS, pid, nice) != 0) {
        return {false, errnoMessage(errno)};
    }
    return {true, QStringLiteral("Priority updated.")};
}

ActionResult performProcessAction(quint32 pid, quint64 startToken, ProcessAction action)
{
    const ActionResult result = performProcessActionImpl(pid, startToken, action);
    auditRecord(QStringLiteral("process.") + processActionName(action),
                QString::number(pid),
                result.ok,
                result.message);
    return result;
}

ActionResult setProcessPriority(quint32 pid, quint64 startToken, ProcessPriority priority)
{
    const ActionResult result = setProcessPriorityImpl(pid, startToken, priority);
    auditRecord(QStringLiteral("process.priority"),
                QStringLiteral("%1 %2").arg(pid).arg(processPriorityName(priority)),
                result.ok,
                result.message);
    return result;
}

} // namespace tmog
