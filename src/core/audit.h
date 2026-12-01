#pragma once

#include <QString>
#include <QVector>

#include <cstdint>

namespace tmog {

struct AuditEntry
{
    qint64 wallMs = 0;
    QString action; // "service.start", "process.end", "startup.set"
    QString target;
    bool ok = false;
    QString message;
};

int maxAuditEntries();
// In-memory append-only log of every mutation; persistence awaits the
// logging milestone, so entries live for the process lifetime.
void auditRecord(const QString &action,
                 const QString &target,
                 bool ok,
                 const QString &message);
QVector<AuditEntry> auditEntries();
void auditClear();
// Newest-first one-line entries (up to maxLines), or the empty-session text.
QString auditSummary(int maxLines);

} // namespace tmog
