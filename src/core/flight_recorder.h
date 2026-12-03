#pragma once

#include "core/metrics.h"

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QVector>

#include <optional>

namespace tmog {

struct TraceProcess
{
    quint32 pid = 0;
    QString name;
    double cpuPercent = 0.0;
    quint64 rssBytes = 0;
};

struct TraceSample
{
    qint64 offsetMs = 0;
    Reading cpu;
    Reading memory;
    Reading pressure;
    quint64 processCount = 0;
    quint64 memoryUsedBytes = 0;
    QString headline; // busiest process at this sample, empty when unknown
    QVector<TraceProcess> topProcesses;
};

struct FlightTrace
{
    int schemaVersion = 1;
    QString product;
    QString platform;
    QString startedIso;
    int cadenceMs = 1000;
    QVector<TraceSample> samples;
};

FlightTrace traceStart(const QString &product, const QString &platform, int cadenceMs);
TraceSample traceSampleFromSnapshot(const MetricsSnapshot &snapshot,
                                    qint64 offsetMs,
                                    int topCount = 8);

// Appends one sample, keeping the trace at or below maxSamples. Returns false
// when the trace is already full, so the caller can stop recording explicitly.
bool traceAppend(FlightTrace &trace,
                 const MetricsSnapshot &snapshot,
                 qint64 offsetMs,
                 int maxSamples = 3600);

QJsonObject traceToJson(const FlightTrace &trace);

// Rejects an unknown schema, a malformed document, an oversized sample list and
// a file above maxBytes. `error` is set to a user-facing reason on failure.
std::optional<FlightTrace> traceFromJson(const QByteArray &data,
                                         QString *error,
                                         qint64 maxBytes = 16 * 1024 * 1024);
std::optional<FlightTrace> traceLoad(const QString &path, QString *error);
bool traceSave(const QString &path, const FlightTrace &trace, QString *error);

qint64 traceDurationMs(const FlightTrace &trace);
QString traceSummary(const FlightTrace &trace);

// Renders the sample series (readings with explicit states, counts, and the
// busiest process per sample) as CSV or Markdown. Per-sample process lists
// beyond the busiest one and reading reasons stay in the .tmx trace, which
// remains the complete artifact.
QString traceToCsv(const FlightTrace &trace);
QString traceToMarkdown(const FlightTrace &trace);
bool traceExportCsv(const QString &path, const FlightTrace &trace, QString *error);
bool traceExportMarkdown(const QString &path, const FlightTrace &trace, QString *error);

} // namespace tmog
