#include "core/app_history.h"
#include "core/metrics.h"
#include "core/settings.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <algorithm>

namespace tmog {

double appHistoryAvgCpu(const AppHistoryEntry &entry)
{
    if (entry.runSeconds <= 0.0) {
        return 0.0;
    }
    return 100.0 * entry.cpuSeconds / entry.runSeconds;
}

int maxAppHistoryApps()
{
    return 2000;
}

QString defaultAppHistoryPath()
{
    return QFileInfo(Settings::defaultFilePath()).absolutePath()
        + QStringLiteral("/apphistory.json");
}

namespace {

constexpr int kHistoryVersion = 1;
constexpr qint64 kMaxHistoryBytes = 2 * 1024 * 1024;

} // namespace

AppHistoryTracker::AppHistoryTracker(QString filePath)
    : m_filePath(std::move(filePath))
{
}

void AppHistoryTracker::update(const QVector<ProcessInfo> &processes, qint64 wallMs)
{
    double dt = 0.0;
    if (m_hasLast) {
        dt = std::clamp(static_cast<double>(wallMs - m_lastWallMs) / 1000.0, 0.0, 3600.0);
    }
    m_lastWallMs = wallMs;
    m_hasLast = true;
    if (dt <= 0.0) {
        return;
    }
    // Aggregate instances first: each app accrues exactly one wall-clock
    // delta per tick no matter how many processes share its name, while CPU
    // time and the memory footprint sum across those instances.
    struct Aggregate
    {
        QString display;
        double cpuSeconds = 0.0;
        quint64 rssSum = 0;
    };
    QHash<QString, Aggregate> byKey;
    for (const ProcessInfo &process : processes) {
        if (process.name.isEmpty()) {
            continue;
        }
        const QString key = process.name.toLower();
        Aggregate &slot = byKey[key];
        if (slot.display.isEmpty()) {
            slot.display = process.name;
        }
        if (process.cpuPercent) {
            slot.cpuSeconds += (*process.cpuPercent / 100.0) * dt;
        }
        slot.rssSum += process.rssBytes;
    }
    for (auto it = byKey.constBegin(); it != byKey.constEnd(); ++it) {
        auto found = m_apps.find(it.key());
        if (found == m_apps.end()) {
            AppHistoryEntry fresh;
            fresh.key = it.key();
            fresh.displayName = it->display;
            found = m_apps.insert(it.key(), fresh);
        }
        found->samples += 1;
        found->runSeconds += dt;
        found->lastSeenMs = wallMs;
        found->peakRssBytes = std::max(found->peakRssBytes, it->rssSum);
        found->cpuSeconds += it->cpuSeconds;
    }
    enforceCap();
}

QVector<AppHistoryEntry> AppHistoryTracker::entries() const
{
    QVector<AppHistoryEntry> out = m_apps.values();
    std::sort(out.begin(), out.end(), [](const AppHistoryEntry &a, const AppHistoryEntry &b) {
        if (a.cpuSeconds != b.cpuSeconds) {
            return a.cpuSeconds > b.cpuSeconds;
        }
        if (a.runSeconds != b.runSeconds) {
            return a.runSeconds > b.runSeconds;
        }
        return a.key < b.key;
    });
    return out;
}

void AppHistoryTracker::reset()
{
    m_apps.clear();
}

bool AppHistoryTracker::save() const
{
    const QFileInfo info(m_filePath);
    if (!QDir().mkpath(info.absolutePath())) {
        return false;
    }
    QJsonArray stored;
    for (const AppHistoryEntry &entry : m_apps) {
        stored.append(QJsonObject{
            {QStringLiteral("key"), entry.key},
            {QStringLiteral("display"), entry.displayName},
            {QStringLiteral("cpu_s"), entry.cpuSeconds},
            {QStringLiteral("run_s"), entry.runSeconds},
            {QStringLiteral("peak_rss"), static_cast<qint64>(entry.peakRssBytes)},
            {QStringLiteral("samples"), static_cast<qint64>(entry.samples)},
            {QStringLiteral("last_seen"), entry.lastSeenMs},
        });
    }
    const QJsonDocument document(QJsonObject{{QStringLiteral("version"), kHistoryVersion},
                                             {QStringLiteral("apps"), stored}});
    QSaveFile file(m_filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    if (file.write(document.toJson(QJsonDocument::Compact)) < 0) {
        file.cancelWriting();
        return false;
    }
    return file.commit();
}

bool AppHistoryTracker::load()
{
    m_apps.clear();
    QFile file(m_filePath);
    if (!file.exists()) {
        return true;
    }
    if (file.size() > kMaxHistoryBytes || !file.open(QIODevice::ReadOnly)) {
        return false;
    }
    QJsonParseError error{};
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        return false;
    }
    const QJsonObject root = document.object();
    if (root.value(QStringLiteral("version")).toInt(-1) != kHistoryVersion) {
        return false;
    }
    const QJsonArray stored = root.value(QStringLiteral("apps")).toArray();
    for (const QJsonValue &value : stored) {
        if (!value.isObject()) {
            continue;
        }
        const QJsonObject object = value.toObject();
        AppHistoryEntry entry;
        entry.key = object.value(QStringLiteral("key")).toString();
        entry.displayName = object.value(QStringLiteral("display")).toString();
        entry.cpuSeconds = object.value(QStringLiteral("cpu_s")).toDouble(0.0);
        entry.runSeconds = object.value(QStringLiteral("run_s")).toDouble(0.0);
        entry.peakRssBytes =
            static_cast<quint64>(object.value(QStringLiteral("peak_rss")).toDouble(0.0));
        entry.samples =
            static_cast<quint64>(object.value(QStringLiteral("samples")).toDouble(0.0));
        entry.lastSeenMs = static_cast<qint64>(
            object.value(QStringLiteral("last_seen")).toDouble(0.0));
        if (entry.key.isEmpty() || entry.cpuSeconds < 0.0 || entry.runSeconds < 0.0) {
            continue;
        }
        m_apps.insert(entry.key, entry);
    }
    enforceCap();
    return true;
}

void AppHistoryTracker::enforceCap()
{
    while (m_apps.size() > maxAppHistoryApps()) {
        auto oldest = m_apps.begin();
        for (auto it = m_apps.begin(); it != m_apps.end(); ++it) {
            if (it->lastSeenMs < oldest->lastSeenMs) {
                oldest = it;
            }
        }
        m_apps.erase(oldest);
    }
}

} // namespace tmog
