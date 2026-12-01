#include "core/metrics_internal.h"

#include <pwd.h>
#include <string.h>
#include <utmpx.h>

namespace tmog::detail {

namespace {

QString boundedField(const char *data, size_t size)
{
    return QString::fromLocal8Bit(data, static_cast<int>(strnlen(data, size)));
}

} // namespace

void readUtmpxSessions(MetricsSnapshot &snapshot)
{
    setutxent();
    while (const utmpx *entry = getutxent()) {
        if (entry->ut_type != USER_PROCESS) {
            continue;
        }
        const QString user = boundedField(entry->ut_user, sizeof(entry->ut_user));
        if (user.isEmpty()) {
            continue;
        }
        SessionInfo session;
        session.user = user;
        session.sessionName = boundedField(entry->ut_line, sizeof(entry->ut_line));
        const QString host = boundedField(entry->ut_host, sizeof(entry->ut_host));
        session.sessionType = sessionTypeForLine(session.sessionName, host);
        session.state = QStringLiteral("Active");
        const qint64 sec = static_cast<qint64>(entry->ut_tv.tv_sec);
        if (sec > 0) {
            session.loginWallMs =
                sec * 1000 + static_cast<qint64>(entry->ut_tv.tv_usec) / 1000;
        }
        snapshot.sessions.append(session);
    }
    endutxent();
}

QVector<UserInfo> enumerateUsersMac(QString &error)
{
    QVector<UserInfo> out;
    setpwent();
    while (const passwd *entry = getpwent()) {
        if (entry->pw_name == nullptr) {
            continue;
        }
        const QString name = QString::fromLocal8Bit(entry->pw_name);
        if (name.isEmpty()) {
            continue;
        }
        const QString gecos =
            entry->pw_gecos != nullptr ? QString::fromLocal8Bit(entry->pw_gecos) : QString();
        const QString home =
            entry->pw_dir != nullptr ? QString::fromLocal8Bit(entry->pw_dir) : QString();
        const QString shell = entry->pw_shell != nullptr
            ? QString::fromLocal8Bit(entry->pw_shell)
            : QString();
        out.append(userInfoFromAccount(name,
                                       static_cast<quint32>(entry->pw_uid),
                                       gecos,
                                       home,
                                       shell));
    }
    endpwent();
    if (out.isEmpty()) {
        error = QStringLiteral("Account lookup returned no users");
    }
    return out;
}

} // namespace tmog::detail
