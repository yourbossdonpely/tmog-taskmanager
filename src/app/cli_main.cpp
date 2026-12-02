#include "core/metrics.h"
#include "core/version.h"

#include <QCoreApplication>
#include <QStringList>
#include <QTextStream>
#include <QThread>

#include <algorithm>
#include <cstring>

namespace {

using tmog::Availability;
using tmog::MetricsSampler;
using tmog::MetricsSnapshot;
using tmog::Reading;

struct Options
{
    bool snapshot = false;
    bool selfTest = false;
    bool help = false;
    bool version = false;
};

Options parseOptions(int argc, char **argv, QStringList &unknown)
{
    Options options;
    for (int index = 1; index < argc; ++index) {
        const char *argument = argv[index];
        if (std::strcmp(argument, "--version") == 0) {
            options.version = true;
        } else if (std::strcmp(argument, "--snapshot") == 0) {
            options.snapshot = true;
        } else if (std::strcmp(argument, "--self-test") == 0) {
            options.selfTest = true;
        } else if (std::strcmp(argument, "--help") == 0 || std::strcmp(argument, "-h") == 0) {
            options.help = true;
        } else {
            unknown.append(QString::fromLocal8Bit(argument));
        }
    }
    return options;
}

void printUsage(QTextStream &out)
{
    out << tmog::productName() << "\n\n"
        << "Usage: tmog-cli [options]\n\n"
        << "Options:\n"
        << "  --snapshot    Print one measurement snapshot and exit\n"
        << "  --self-test   Report every provider's state; exit 1 if the core fails\n"
        << "  --version     Print the product name and version, then exit\n"
        << "  --help        Show this help\n";
}

QString stateName(const Reading &reading)
{
    switch (reading.state) {
    case Availability::Available:
        return QStringLiteral("available");
    case Availability::Pending:
        return QStringLiteral("pending");
    case Availability::Unavailable:
        return QStringLiteral("unavailable");
    case Availability::Denied:
        return QStringLiteral("denied");
    }
    return QStringLiteral("unknown");
}

QString readingText(const Reading &reading, const QString &unit = QString())
{
    if (!reading.hasValue()) {
        return QStringLiteral("—");
    }
    QString text;
    if (unit == QStringLiteral("percent")) {
        text = QStringLiteral("%1%").arg(reading.value, 0, 'f', 1);
    } else if (unit == QStringLiteral("bytes")) {
        text = tmog::formatBytes(static_cast<quint64>(reading.value));
    } else if (unit == QStringLiteral("ratio")) {
        text = QStringLiteral("%1").arg(reading.value, 0, 'f', 2);
    } else {
        text = QStringLiteral("%1").arg(reading.value, 0, 'f', 2);
    }
    return text;
}

QString pad(const QString &text, int width)
{
    return text.leftJustified(width, QLatin1Char(' '));
}

// Counter deltas need two samples. A sampler can already hold an aggregate CPU
// reading while the per-core counter still needs its own delta, so both are
// checked before the report is printed.
bool needsAnotherSample(const MetricsSnapshot &snapshot)
{
    if (!snapshot.cpuPercent.hasValue()) {
        return true;
    }
    for (const tmog::CoreLoad &core : snapshot.cores) {
        if (!core.percent.hasValue()) {
            return true;
        }
    }
    return false;
}

MetricsSnapshot settledSnapshot(MetricsSampler &sampler)
{
    MetricsSnapshot snapshot = sampler.sample();
    if (needsAnotherSample(snapshot)) {
        QThread::msleep(350);
        snapshot = sampler.sample();
    }
    return snapshot;
}

void printSnapshot(QTextStream &out, const MetricsSnapshot &snapshot)
{
    out << tmog::versionLine() << "\n";
    out << tmog::formatBytes(snapshot.memoryTotalBytes) << " RAM · "
        << snapshot.logicalCpus << " logical CPUs · " << snapshot.processCount
        << " processes";
    if (!snapshot.systemInfo.osName.isEmpty()) {
        out << " · " << snapshot.systemInfo.osName;
    }
    out << "\n\n";

    const auto line = [&out](const QString &name, const QString &value, const QString &detail) {
        out << pad(name, 12) << pad(value, 14) << detail << "\n";
    };
    line(QStringLiteral("CPU"),
         readingText(snapshot.cpuPercent, QStringLiteral("percent")),
         snapshot.cpuPercent.hasValue() ? QString()
                                        : snapshot.cpuPercent.detail);
    if (!snapshot.cores.isEmpty()) {
        int readable = 0;
        double busiest = 0.0;
        double total = 0.0;
        for (const tmog::CoreLoad &core : snapshot.cores) {
            if (!core.percent.hasValue()) {
                continue;
            }
            ++readable;
            busiest = qMax(busiest, core.percent.value);
            total += core.percent.value;
        }
        line(QStringLiteral("Cores"),
             QStringLiteral("%1").arg(snapshot.cores.size()),
             readable > 0 ? QStringLiteral("busiest %1% · mean %2%")
                                .arg(busiest, 0, 'f', 0)
                                .arg(total / readable, 0, 'f', 0)
                          : snapshot.cores.first().percent.detail);
    }
    line(QStringLiteral("Memory"),
         readingText(snapshot.memoryPercent, QStringLiteral("percent")),
         snapshot.memoryTotalBytes > 0
             ? QStringLiteral("%1 of %2")
                   .arg(tmog::formatBytes(snapshot.memoryUsedBytes),
                        tmog::formatBytes(snapshot.memoryTotalBytes))
             : snapshot.memoryPercent.detail);
    line(QStringLiteral("Storage"),
         readingText(snapshot.storagePercent, QStringLiteral("percent")),
         snapshot.storageName.isEmpty() ? snapshot.storagePercent.detail
                                        : snapshot.storageName);
    line(QStringLiteral("Network"),
         snapshot.networkDownPerSecond.hasValue()
             ? QStringLiteral("↓ %1 ↑ %2")
                   .arg(tmog::formatRate(snapshot.networkDownPerSecond.value),
                        tmog::formatRate(snapshot.networkUpPerSecond.value))
             : QStringLiteral("—"),
         snapshot.networkDownPerSecond.detail);
    line(QStringLiteral("Pressure"),
         readingText(snapshot.processPressure, QStringLiteral("ratio")),
         snapshot.processPressure.detail);
    line(QStringLiteral("GPU"),
         readingText(snapshot.gpu.utilization, QStringLiteral("percent")),
         snapshot.gpu.utilization.detail);
    line(QStringLiteral("Temperature"),
         snapshot.thermal.cpuDieC.hasValue()
             ? tmog::formatTemp(snapshot.thermal.cpuDieC.value)
             : QStringLiteral("—"),
         snapshot.thermal.cpuDieC.detail);

    QVector<tmog::ProcessInfo> processes = snapshot.processes;
    std::sort(processes.begin(), processes.end(), [](const auto &a, const auto &b) {
        return a.cpuPercent.value_or(0.0) > b.cpuPercent.value_or(0.0);
    });
    if (!processes.isEmpty()) {
        out << "\nTop processes by CPU:\n";
        const int shown = qMin(8, processes.size());
        for (int index = 0; index < shown; ++index) {
            const tmog::ProcessInfo &process = processes.at(index);
            out << "  " << pad(process.name, 28) << pad(QString::number(process.pid), 8)
                << pad(process.cpuPercent.has_value()
                           ? QStringLiteral("%1%").arg(*process.cpuPercent, 0, 'f', 1)
                           : QStringLiteral("—"),
                       9)
                << tmog::formatBytes(process.rssBytes) << "\n";
        }
    }
}

struct ProviderRow
{
    QString name;
    Reading reading;
    QString detail;
};

// Network is available when either direction is; prefer the reading that has a
// value so its detail explains a partial provider.
Reading networkReading(const MetricsSnapshot &snapshot)
{
    if (snapshot.networkDownPerSecond.hasValue()) {
        return snapshot.networkDownPerSecond;
    }
    if (snapshot.networkUpPerSecond.hasValue()) {
        return snapshot.networkUpPerSecond;
    }
    return snapshot.networkDownPerSecond;
}

void printSelfTest(QTextStream &out, const MetricsSnapshot &snapshot)
{
    const Reading network = networkReading(snapshot);
    QVector<ProviderRow> rows{
        {QStringLiteral("CPU"), snapshot.cpuPercent, QString()},
        {QStringLiteral("CPU cores"),
         snapshot.cores.isEmpty()
             ? Reading::unavailable(QStringLiteral("Per-core counters unavailable"))
             : snapshot.cores.first().percent,
         QStringLiteral("%1 logical processors")
             .arg(snapshot.cores.isEmpty() ? 0 : snapshot.cores.size())},
        {QStringLiteral("Memory"), snapshot.memoryPercent, QString()},
        {QStringLiteral("Storage"), snapshot.storagePercent, snapshot.storageName},
        {QStringLiteral("Network"), network, QString()},
        {QStringLiteral("Process pressure"), snapshot.processPressure, QString()},
        {QStringLiteral("Processes"),
         snapshot.processes.isEmpty()
             ? Reading::unavailable(QStringLiteral("No process rows"))
             : Reading::available(static_cast<double>(snapshot.processes.size())),
         QStringLiteral("%1 rows").arg(snapshot.processes.size())},
        {QStringLiteral("GPU"), snapshot.gpu.utilization, QString()},
        {QStringLiteral("Thermal"), snapshot.thermal.cpuDieC, QString()},
        {QStringLiteral("Power"), snapshot.power.macWatts, QString()},
        {QStringLiteral("Frequency"), snapshot.frequency.averageMHz, QString()},
        {QStringLiteral("Startup apps"),
         snapshot.startupEntries.isEmpty()
             ? Reading::unavailable(QStringLiteral("No startup entries"))
             : Reading::available(static_cast<double>(snapshot.startupEntries.size())),
         QStringLiteral("%1 entries").arg(snapshot.startupEntries.size())},
        {QStringLiteral("Connections"),
         snapshot.connections.isEmpty()
             ? Reading::unavailable(QStringLiteral("No connections"))
             : Reading::available(static_cast<double>(snapshot.connections.size())),
         QStringLiteral("%1 endpoints").arg(snapshot.connections.size())},
        {QStringLiteral("Users"),
         snapshot.usersError.isEmpty()
             ? Reading::available(static_cast<double>(snapshot.users.size()))
             : Reading::unavailable(snapshot.usersError),
         QStringLiteral("%1 accounts · %2 sessions")
             .arg(snapshot.users.size())
             .arg(snapshot.sessions.size())},
        {QStringLiteral("Services"),
         snapshot.servicesError.isEmpty()
             ? Reading::available(static_cast<double>(snapshot.services.size()))
             : Reading::unavailable(snapshot.servicesError),
         QStringLiteral("%1 services").arg(snapshot.services.size())},
        {QStringLiteral("Installed apps"),
         snapshot.appsError.isEmpty()
             ? Reading::available(static_cast<double>(snapshot.apps.size()))
             : Reading::unavailable(snapshot.appsError),
         QStringLiteral("%1 applications").arg(snapshot.apps.size())},
    };

    out << tmog::versionLine() << "\n";
    out << "Provider self-test (unavailable sensors are warnings, not failures):\n\n";
    out << pad(QStringLiteral("Provider"), 18) << pad(QStringLiteral("State"), 14)
        << QStringLiteral("Detail") << "\n";
    int unavailable = 0;
    for (const ProviderRow &row : rows) {
        if (!row.reading.hasValue()) {
            ++unavailable;
        }
        QString detail = row.detail;
        if (detail.isEmpty()) {
            detail = row.reading.hasValue() ? QStringLiteral("ok") : row.reading.detail;
        } else if (!row.reading.hasValue() && !row.reading.detail.isEmpty()) {
            detail += QStringLiteral(" · ") + row.reading.detail;
        }
        out << pad(row.name, 18) << pad(stateName(row.reading), 14) << detail << "\n";
    }

    const bool coreOk = snapshot.cpuPercent.hasValue() && snapshot.memoryPercent.hasValue();
    out << "\n" << (coreOk ? "Core providers: ok" : "Core providers: FAILED");
    if (!coreOk) {
        out << " (CPU: " << stateName(snapshot.cpuPercent)
            << ", memory: " << stateName(snapshot.memoryPercent) << ")";
    }
    out << "\n" << unavailable << " provider(s) unavailable on this machine.\n";
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("TaskManagerOG"));
    QCoreApplication::setOrganizationName(QStringLiteral("Don Pely"));

    QStringList unknown;
    const Options options = parseOptions(argc, argv, unknown);
    QTextStream out(stdout);
    QTextStream err(stderr);

    if (options.version) {
        out << tmog::versionLine() << "\n";
        return 0;
    }
    if (options.help) {
        printUsage(out);
        return 0;
    }
    if (!unknown.isEmpty()) {
        err << "Unknown option: " << unknown.first() << "\n\n";
        printUsage(err);
        return 2;
    }
    if (!options.snapshot && !options.selfTest) {
        printUsage(out);
        return 2;
    }

    MetricsSampler sampler;
    const MetricsSnapshot snapshot = settledSnapshot(sampler);

    if (options.snapshot) {
        printSnapshot(out, snapshot);
    }
    if (options.selfTest) {
        printSelfTest(out, snapshot);
    }

    const bool coreOk = snapshot.cpuPercent.hasValue() && snapshot.memoryPercent.hasValue();
    return coreOk ? 0 : 1;
}
