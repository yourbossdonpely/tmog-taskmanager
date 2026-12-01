#ifndef _WIN32_WINNT
#  define _WIN32_WINNT 0x0601
#endif

#include "core/process_actions.h"
#include "core/audit.h"

#include <QCoreApplication>

#include <windows.h>
#include <tlhelp32.h>

#include <optional>

namespace tmog {

namespace {

std::optional<quint64> readStartToken(quint32 pid)
{
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) {
        return std::nullopt;
    }
    FILETIME creation{};
    FILETIME exitTime{};
    FILETIME kernel{};
    FILETIME user{};
    const bool ok = GetProcessTimes(process, &creation, &exitTime, &kernel, &user);
    CloseHandle(process);
    if (!ok) {
        return std::nullopt;
    }
    ULARGE_INTEGER value;
    value.LowPart = creation.dwLowDateTime;
    value.HighPart = creation.dwHighDateTime;
    return value.QuadPart;
}

QString accessMessage(DWORD error)
{
    if (error == ERROR_ACCESS_DENIED) {
        return QStringLiteral("Access denied (requires elevation).");
    }
    return QStringLiteral("Operation failed (error %1).").arg(error);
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
    switch (action) {
    case ProcessAction::End:
    case ProcessAction::ForceKill: {
        // NOTE: a graceful WM_CLOSE attempt before terminating is follow-up
        // work; both tiers terminate with confirmation for now.
        HANDLE process = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
        if (!process) {
            return {false, accessMessage(GetLastError())};
        }
        const bool ok = TerminateProcess(process, 1);
        const DWORD error = GetLastError();
        CloseHandle(process);
        if (!ok) {
            return {false, accessMessage(error)};
        }
        return {true, QStringLiteral("Process terminated.")};
    }
    case ProcessAction::Suspend:
    case ProcessAction::Resume: {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snap == INVALID_HANDLE_VALUE) {
            return {false, QStringLiteral("Could not enumerate threads.")};
        }
        int handled = 0;
        int denied = 0;
        THREADENTRY32 entry{};
        entry.dwSize = sizeof(entry);
        if (Thread32First(snap, &entry)) {
            do {
                if (entry.th32OwnerProcessID != pid) {
                    continue;
                }
                HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME, FALSE, entry.th32ThreadID);
                if (!thread) {
                    ++denied;
                    continue;
                }
                DWORD result = 0;
                if (action == ProcessAction::Suspend) {
                    result = SuspendThread(thread);
                } else {
                    result = ResumeThread(thread);
                }
                if (result != static_cast<DWORD>(-1)) {
                    ++handled;
                } else {
                    ++denied;
                }
                CloseHandle(thread);
            } while (Thread32Next(snap, &entry));
        }
        CloseHandle(snap);
        if (handled == 0) {
            return {false,
                    denied > 0 ? QStringLiteral("Access denied (requires elevation).")
                               : QStringLiteral("No threads found; the process may have exited.")};
        }
        return {true,
                action == ProcessAction::Suspend
                    ? QStringLiteral("Suspended %1 thread(s).").arg(handled)
                    : QStringLiteral("Resumed %1 thread(s).").arg(handled)};
    }
    }
    return {false, QStringLiteral("Unknown action.")};
}

static ActionResult setProcessPriorityImpl(quint32 pid,
                                                       quint64 startToken,
                                                       ProcessPriority priority)
{
    const ActionResult identity = validated(pid, startToken);
    if (!identity.ok) {
        return identity;
    }
    DWORD cls = NORMAL_PRIORITY_CLASS;
    switch (priority) {
    case ProcessPriority::Low:
        cls = IDLE_PRIORITY_CLASS;
        break;
    case ProcessPriority::Normal:
        cls = NORMAL_PRIORITY_CLASS;
        break;
    case ProcessPriority::High:
        cls = HIGH_PRIORITY_CLASS;
        break;
    }
    HANDLE process = OpenProcess(PROCESS_SET_INFORMATION, FALSE, pid);
    if (!process) {
        return {false, accessMessage(GetLastError())};
    }
    const bool ok = SetPriorityClass(process, cls);
    const DWORD error = GetLastError();
    CloseHandle(process);
    if (!ok) {
        return {false, accessMessage(error)};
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
