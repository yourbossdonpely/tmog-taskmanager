#include "core/flight_recorder.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QSaveFile>

#include <algorithm>

namespace tmog {

namespace {

constexpr const char *kSchema = "tmog-trace";
constexpr int kSchemaVersion = 1;
constexpr int kMaxSamples = 200000;

QJsonValue readingValue(const Reading &reading)
{
    return reading.hasValue() ? QJsonValue(reading.value) : QJsonValue();
}

Reading readingFrom(const QJsonObject &object, const QString &key, const QString &reason)
{
    const QJsonValue value = object.value(key);
    if (!value.isDouble()) {
        return Reading::unavailable(reason);
    }
    return Reading::available(value.toDouble());
}

QJsonObject processToJson(const TraceProcess &process)
{
    QJsonObject object;
    object.insert(QStringLiteral("pid"), static_cast<int>(process.pid));
    object.insert(QStringLiteral("name"), process.name);
    object.insert(QStringLiteral("cpu"), process.cpuPercent);
    object.insert(QStringLiteral("rss"), static_cast<double>(process.rssBytes));
    return object;
}

std::optional<TraceProcess> processFromJson(const QJsonObject &object)
{
    const QString name = object.value(QStringLiteral("name")).toString();
    if (name.isEmpty()) {
        return std::nullopt;
    }
    TraceProcess process;
    process.name = name;
    process.pid = static_cast<quint32>(object.value(QStringLiteral("pid")).toInt());
    process.cpuPercent = object.value(QStringLiteral("cpu")).toDouble();
    process.rssBytes = static_cast<quint64>(object.value(QStringLiteral("rss")).toDouble());
    return process;
}

} // namespace

FlightTrace traceStart(const QString &product, const QString &platform, int cadenceMs)
{
    FlightTrace trace;
    trace.schemaVersion = kSchemaVersion;
    trace.product = product;
    trace.platform = platform;
    trace.cadenceMs = qBound(250, cadenceMs, 10000);
    trace.startedIso = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    return trace;
}

TraceSample traceSampleFromSnapshot(const MetricsSnapshot &snapshot, qint64 offsetMs, int topCount)
{
    TraceSample sample;
    sample.offsetMs = offsetMs;
    sample.cpu = snapshot.cpuPercent;
    sample.memory = snapshot.memoryPercent;
    sample.pressure = snapshot.processPressure;
    sample.processCount = snapshot.processCount;
    sample.memoryUsedBytes = snapshot.memoryUsedBytes;

    QVector<TraceProcess> processes;
    processes.reserve(snapshot.processes.size());
    for (const ProcessInfo &info : snapshot.processes) {
        TraceProcess process;
        process.pid = info.pid;
        process.name = info.name;
        process.cpuPercent = info.cpuPercent.value_or(0.0);
        process.rssBytes = info.rssBytes;
        processes.append(process);
    }
    std::sort(processes.begin(), processes.end(), [](const TraceProcess &a, const TraceProcess &b) {
        if (a.cpuPercent != b.cpuPercent) {
            return a.cpuPercent > b.cpuPercent;
        }
        return a.rssBytes > b.rssBytes;
    });
    if (processes.size() > qMax(0, topCount)) {
        processes.resize(qMax(0, topCount));
    }
    if (!processes.isEmpty() && processes.first().cpuPercent > 0.05) {
        sample.headline = processes.first().name;
    }
    sample.topProcesses = processes;
    return sample;
}

bool traceAppend(FlightTrace &trace, const MetricsSnapshot &snapshot, qint64 offsetMs, int maxSamples)
{
    if (trace.samples.size() >= maxSamples) {
        return false;
    }
    trace.samples.append(traceSampleFromSnapshot(snapshot, offsetMs));
    return true;
}

QJsonObject traceToJson(const FlightTrace &trace)
{
    QJsonArray samples;
    for (const TraceSample &sample : trace.samples) {
        QJsonObject object;
        object.insert(QStringLiteral("t"), static_cast<double>(sample.offsetMs));
        object.insert(QStringLiteral("cpu"), readingValue(sample.cpu));
        object.insert(QStringLiteral("memory"), readingValue(sample.memory));
        object.insert(QStringLiteral("pressure"), readingValue(sample.pressure));
        object.insert(QStringLiteral("processCount"), static_cast<double>(sample.processCount));
        object.insert(QStringLiteral("memoryUsed"),
                      static_cast<double>(sample.memoryUsedBytes));
        if (!sample.headline.isEmpty()) {
            object.insert(QStringLiteral("headline"), sample.headline);
        }
        QJsonArray processes;
        for (const TraceProcess &process : sample.topProcesses) {
            processes.append(processToJson(process));
        }
        object.insert(QStringLiteral("top"), processes);
        samples.append(object);
    }

    QJsonObject root;
    root.insert(QStringLiteral("schema"), QString::fromLatin1(kSchema));
    root.insert(QStringLiteral("version"), trace.schemaVersion);
    root.insert(QStringLiteral("product"), trace.product);
    root.insert(QStringLiteral("platform"), trace.platform);
    root.insert(QStringLiteral("started"), trace.startedIso);
    root.insert(QStringLiteral("cadenceMs"), trace.cadenceMs);
    root.insert(QStringLiteral("samples"), samples);
    return root;
}

std::optional<FlightTrace> traceFromJson(const QByteArray &data, QString *error, qint64 maxBytes)
{
    const auto fail = [error](const QString &reason) -> std::optional<FlightTrace> {
        if (error != nullptr) {
            *error = reason;
        }
        return std::nullopt;
    };

    if (data.size() > maxBytes) {
        return fail(QStringLiteral("Trace is larger than %1 MB").arg(maxBytes / (1024 * 1024)));
    }
    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        return fail(QStringLiteral("Trace is not valid JSON (offset %1)").arg(parseError.offset));
    }
    if (!document.isObject()) {
        return fail(QStringLiteral("Trace must be a JSON object"));
    }
    const QJsonObject root = document.object();
    if (root.value(QStringLiteral("schema")).toString() != QString::fromLatin1(kSchema)) {
        return fail(QStringLiteral("Not a Task Manager OG trace"));
    }
    const int version = root.value(QStringLiteral("version")).toInt(-1);
    if (version != kSchemaVersion) {
        return fail(QStringLiteral("Unsupported trace version %1").arg(version));
    }
    const QJsonValue samplesValue = root.value(QStringLiteral("samples"));
    if (!samplesValue.isArray()) {
        return fail(QStringLiteral("Trace has no sample list"));
    }
    const QJsonArray samplesArray = samplesValue.toArray();
    if (samplesArray.size() > kMaxSamples) {
        return fail(QStringLiteral("Trace has more than %1 samples").arg(kMaxSamples));
    }

    FlightTrace trace;
    trace.schemaVersion = version;
    trace.product = root.value(QStringLiteral("product")).toString();
    trace.platform = root.value(QStringLiteral("platform")).toString();
    trace.startedIso = root.value(QStringLiteral("started")).toString();
    trace.cadenceMs = qBound(250, root.value(QStringLiteral("cadenceMs")).toInt(1000), 10000);
    trace.samples.reserve(samplesArray.size());

    for (const QJsonValue &value : samplesArray) {
        if (!value.isObject()) {
            return fail(QStringLiteral("Trace contains a malformed sample"));
        }
        const QJsonObject object = value.toObject();
        TraceSample sample;
        sample.offsetMs = static_cast<qint64>(object.value(QStringLiteral("t")).toDouble());
        if (sample.offsetMs < 0) {
            return fail(QStringLiteral("Trace contains a negative timestamp"));
        }
        sample.cpu = readingFrom(object, QStringLiteral("cpu"), QStringLiteral("Not captured"));
        sample.memory =
            readingFrom(object, QStringLiteral("memory"), QStringLiteral("Not captured"));
        sample.pressure =
            readingFrom(object, QStringLiteral("pressure"), QStringLiteral("Not captured"));
        sample.processCount =
            static_cast<quint64>(object.value(QStringLiteral("processCount")).toDouble());
        sample.memoryUsedBytes =
            static_cast<quint64>(object.value(QStringLiteral("memoryUsed")).toDouble());
        sample.headline = object.value(QStringLiteral("headline")).toString();
        const QJsonArray processes = object.value(QStringLiteral("top")).toArray();
        for (const QJsonValue &processValue : processes) {
            if (!processValue.isObject()) {
                continue;
            }
            if (const auto process = processFromJson(processValue.toObject())) {
                sample.topProcesses.append(*process);
            }
        }
        trace.samples.append(sample);
    }

    if (error != nullptr) {
        error->clear();
    }
    return trace;
}

std::optional<FlightTrace> traceLoad(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error != nullptr) {
            *error = QStringLiteral("Could not open the trace file");
        }
        return std::nullopt;
    }
    const QByteArray data = file.read(16 * 1024 * 1024 + 1);
    return traceFromJson(data, error);
}

bool traceSave(const QString &path, const FlightTrace &trace, QString *error)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error != nullptr) {
            *error = QStringLiteral("Could not write the trace file");
        }
        return false;
    }
    const QByteArray data =
        QJsonDocument(traceToJson(trace)).toJson(QJsonDocument::Indented);
    if (file.write(data) != data.size() || !file.commit()) {
        if (error != nullptr) {
            *error = QStringLiteral("Could not finish writing the trace file");
        }
        return false;
    }
    if (error != nullptr) {
        error->clear();
    }
    return true;
}

qint64 traceDurationMs(const FlightTrace &trace)
{
    if (trace.samples.isEmpty()) {
        return 0;
    }
    return trace.samples.last().offsetMs - trace.samples.first().offsetMs;
}

QString traceSummary(const FlightTrace &trace)
{
    if (trace.samples.isEmpty()) {
        return QStringLiteral("Empty trace");
    }
    const qint64 durationMs = traceDurationMs(trace);
    const qint64 seconds = durationMs / 1000;
    const QString duration = seconds >= 60
        ? QStringLiteral("%1 min %2 s").arg(seconds / 60).arg(seconds % 60)
        : QStringLiteral("%1 s").arg(seconds);
    return QStringLiteral("%1 samples · %2 · %3 ms cadence")
        .arg(trace.samples.size())
        .arg(duration)
        .arg(trace.cadenceMs);
}

} // namespace tmog
