#pragma once

#include <QHash>
#include <QString>
#include <QVector>

namespace tmog {

struct ProcessInfo; // core/metrics.h; the full definition is only needed in the .cpp

struct AppHistoryEntry
{
    QString key; // lowercased process name; entries merge case-insensitively
    QString displayName; // first-recorded casing
    double cpuSeconds = 0.0; // CPU time, summed across same-name instances
    double runSeconds = 0.0; // wall time observed alive (one delta per tick)
    quint64 peakRssBytes = 0; // peak summed RSS across same-name instances
    quint64 samples = 0; // ticks observed
    qint64 lastSeenMs = 0; // wall clock
};

double appHistoryAvgCpu(const AppHistoryEntry &entry);
int maxAppHistoryApps();
QString defaultAppHistoryPath();

// Accumulates per-application CPU/memory usage from sampler ticks and keeps it
// across sessions in a JSON file. The first update only registers the clock;
// every later update attributes one wall-clock delta per app while CPU time
// and RSS sum across same-name instances.
class AppHistoryTracker
{
public:
    explicit AppHistoryTracker(QString filePath = defaultAppHistoryPath());

    void update(const QVector<ProcessInfo> &processes, qint64 wallMs);
    QVector<AppHistoryEntry> entries() const; // sorted by CPU time, descending
    void reset();
    bool save() const;
    bool load();
    QString filePath() const { return m_filePath; }

private:
    void enforceCap();

    QHash<QString, AppHistoryEntry> m_apps;
    QString m_filePath;
    qint64 m_lastWallMs = 0;
    bool m_hasLast = false;
};

} // namespace tmog
