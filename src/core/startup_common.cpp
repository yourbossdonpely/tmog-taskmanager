#include "core/startup_actions.h"

#include "core/metrics_internal.h"

namespace tmog {

QByteArray startupApprovalBlob(bool disabled, quint64 filetime)
{
    QByteArray blob(12, '\0');
    if (disabled) {
        blob[0] = '\x02';
    }
    for (int i = 0; i < 8; ++i) {
        blob[4 + i] = static_cast<char>((filetime >> (i * 8)) & 0xff);
    }
    return blob;
}

StartupState startupApprovalState(const QByteArray &blob, bool exists)
{
    // Measured on real machines: enabled entries carry 0x00/0x01/0x03, disabled
    // entries carry 0x02, always with a trailing FILETIME. Absent means enabled.
    if (!exists) {
        return StartupState::Enabled;
    }
    if (blob.isEmpty()) {
        return StartupState::Unknown;
    }
    const auto first = static_cast<unsigned char>(blob.at(0));
    if (first == 0x02) {
        return StartupState::Disabled;
    }
    if (first == 0x00 || first == 0x01 || first == 0x03) {
        return StartupState::Enabled;
    }
    return StartupState::Unknown;
}

namespace detail {

void readStartup(PlatformState &state, MetricsSnapshot &snapshot)
{
    const qint64 now = steadyMs();
    if (state.startupEnumMs != 0 && now - state.startupEnumMs < 10000) {
        snapshot.startupEntries = state.startupCache;
        return;
    }
#if defined(Q_OS_WIN)
    state.startupCache = enumerateStartupWin();
#elif defined(Q_OS_MACOS)
    state.startupCache = enumerateStartupMac();
#else
    state.startupCache = enumerateStartupLinux();
#endif
    state.startupEnumMs = now;
    snapshot.startupEntries = state.startupCache;
}

} // namespace detail

} // namespace tmog
