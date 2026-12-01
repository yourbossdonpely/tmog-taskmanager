#include "core/audit.h"
#include "core/metrics.h"

#include <QDateTime>
#include <QMutex>
#include <QMutexLocker>
#include <QStringList>

namespace tmog {

namespace {

QMutex mutex;
QVector<AuditEntry> entries;

} // namespace

int maxAuditEntries()
{
    return 200;
}

void auditRecord(const QString &action,
                 const QString &target,
                 bool ok,
                 const QString &message)
{
    AuditEntry entry;
    entry.wallMs = QDateTime::currentMSecsSinceEpoch();
    entry.action = action;
    entry.target = target;
    entry.ok = ok;
    entry.message = message;
    const QMutexLocker lock(&mutex);
    entries.append(entry);
    while (entries.size() > maxAuditEntries()) {
        entries.removeFirst();
    }
}

QVector<AuditEntry> auditEntries()
{
    const QMutexLocker lock(&mutex);
    return entries;
}

void auditClear()
{
    const QMutexLocker lock(&mutex);
    entries.clear();
}

QString auditSummary(int maxLines)
{
    const QMutexLocker lock(&mutex);
    if (entries.isEmpty()) {
        return QStringLiteral("No actions yet this session");
    }
    QStringList lines;
    for (int i = entries.size() - 1; i >= 0 && lines.size() < maxLines; --i) {
        const AuditEntry &entry = entries.at(i);
        lines.append(QStringLiteral("%1 · %2 %3 — %4%5")
                         .arg(formatStartTime(entry.wallMs),
                              entry.action,
                              entry.target,
                              entry.ok ? QString() : QStringLiteral("FAILED: "),
                              entry.message));
    }
    return lines.join(QLatin1Char('\n'));
}

} // namespace tmog
