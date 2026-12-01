#pragma once

#include "core/process_actions.h"

#include <QString>

namespace tmog {

enum class ServiceAction {
    Start,
    Stop,
    Restart,
};

struct ServiceAccess
{
    bool canStart = false;
    bool canStop = false;
    QString reason; // non-empty when restricted
};

inline QString serviceActionName(ServiceAction action)
{
    switch (action) {
    case ServiceAction::Start:
        return QStringLiteral("start");
    case ServiceAction::Stop:
        return QStringLiteral("stop");
    case ServiceAction::Restart:
        return QStringLiteral("restart");
    }
    return QStringLiteral("unknown");
}

// Blocking; safe to call from a worker thread. Never elevates: refused and
// denied operations fail with a reason. Every call appends an audit entry.
ActionResult performServiceAction(const QString &name, ServiceAction action);

// Permission probe for controls. Windows opens the service with the needed
// access; macOS reports whether it can find the launchd property list; Linux
// leaves the decision to the attempt itself and stays permissive.
ServiceAccess queryServiceAccess(const QString &name);

} // namespace tmog
