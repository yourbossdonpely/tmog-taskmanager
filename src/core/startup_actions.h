#pragma once

#include "core/metrics.h"
#include "core/process_actions.h"

#include <QByteArray>
#include <QString>

namespace tmog {

// Toggles a startup entry by its provider-issued id ("win-run:...", "xdg:...",
// "launchd:..."). Unknown ids and machine-scope entries without elevation are
// refused with a reason; nothing is ever half-written.
ActionResult setStartupEnabled(const QString &id, bool enabled);

// Windows StartupApproved blob: absent = enabled, leading 0x02 = disabled,
// leading 0x00 = enabled. Anything else is unknown, never guessed.
QByteArray startupApprovalBlob(bool disabled, quint64 filetime = 0);
StartupState startupApprovalState(const QByteArray &blob, bool exists);

} // namespace tmog
