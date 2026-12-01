#pragma once

#include "core/process_actions.h"

#include <QString>

namespace tmog {

// Runs the platform uninstaller named by token ("win:<command>",
// "dpkg:<package>", "rpm:<package>", "trash:<bundle-path>"). Blocking; safe
// to call from a worker thread. Never elevates: failures carry the reason.
// Every call appends an audit entry.
ActionResult uninstallApp(const QString &name, const QString &token);

} // namespace tmog
