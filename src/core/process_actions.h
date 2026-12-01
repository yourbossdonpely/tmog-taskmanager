#pragma once

#include <QString>

#include <cstdint>

namespace tmog {

enum class ProcessAction {
    End,
    ForceKill,
    Suspend,
    Resume,
};

// Priority tiers mapped per platform (Windows classes, POSIX nice).
enum class ProcessPriority {
    Low,
    Normal,
    High,
};

struct ActionResult
{
    bool ok = false;
    QString message;
};

inline QString processActionName(ProcessAction action)
{
    switch (action) {
    case ProcessAction::End:
        return QStringLiteral("end");
    case ProcessAction::ForceKill:
        return QStringLiteral("force-kill");
    case ProcessAction::Suspend:
        return QStringLiteral("suspend");
    case ProcessAction::Resume:
        return QStringLiteral("resume");
    }
    return QStringLiteral("unknown");
}

inline QString processPriorityName(ProcessPriority priority)
{
    switch (priority) {
    case ProcessPriority::Low:
        return QStringLiteral("low");
    case ProcessPriority::Normal:
        return QStringLiteral("normal");
    case ProcessPriority::High:
        return QStringLiteral("high");
    }
    return QStringLiteral("unknown");
}

// Acts on (pid, startToken) after re-validating identity: if the process
// exited or the PID was reused, the action is refused and nothing is sent.
// PID 0 and our own PID are always refused.
ActionResult performProcessAction(quint32 pid, quint64 startToken, ProcessAction action);
ActionResult setProcessPriority(quint32 pid, quint64 startToken, ProcessPriority priority);

} // namespace tmog
