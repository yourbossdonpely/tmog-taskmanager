#include "core/updater.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>

namespace tmog {

namespace {

bool isSha256Hex(const QString &text)
{
    if (text.size() != 64) {
        return false;
    }
    for (const QChar c : text) {
        const bool digit = c >= QLatin1Char('0') && c <= QLatin1Char('9');
        const bool lower = c >= QLatin1Char('a') && c <= QLatin1Char('f');
        const bool upper = c >= QLatin1Char('A') && c <= QLatin1Char('F');
        if (!digit && !lower && !upper) {
            return false;
        }
    }
    return true;
}

QVector<long long> versionParts(const QString &version)
{
    QString text = version.trimmed();
    if (text.startsWith(QLatin1Char('v')) || text.startsWith(QLatin1Char('V'))) {
        text.remove(0, 1);
    }
    const int dash = text.indexOf(QLatin1Char('-'));
    if (dash >= 0) {
        text = text.left(dash);
    }
    QVector<long long> parts;
    for (const QString &part : text.split(QLatin1Char('.'))) {
        bool ok = false;
        const long long value = part.toLongLong(&ok);
        parts.append(ok ? value : 0);
    }
    return parts;
}

} // namespace

std::optional<UpdateManifest> parseUpdateManifest(const QByteArray &data)
{
    QJsonParseError error{};
    const QJsonDocument document = QJsonDocument::fromJson(data, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        return std::nullopt;
    }
    const QJsonObject root = document.object();
    if (root.value(QStringLiteral("schema")).toInt(-1) != 1
        || root.value(QStringLiteral("kind")).toString() != QStringLiteral("release-manifest")
        || !root.value(QStringLiteral("product"))
                .toString()
                .startsWith(QStringLiteral("TaskManagerOG"))) {
        return std::nullopt;
    }
    UpdateManifest manifest;
    manifest.version = root.value(QStringLiteral("version")).toString().trimmed();
    manifest.tag = root.value(QStringLiteral("tag")).toString().trimmed();
    manifest.channel = root.value(QStringLiteral("channel")).toString().trimmed();
    manifest.publishedAt = root.value(QStringLiteral("published_at")).toString().trimmed();
    if (manifest.version.isEmpty() || !manifest.version.at(0).isDigit()) {
        return std::nullopt;
    }
    const QJsonArray assets = root.value(QStringLiteral("assets")).toArray();
    if (assets.isEmpty()) {
        return std::nullopt;
    }
    for (const QJsonValue &value : assets) {
        const QJsonObject entry = value.toObject();
        UpdateAsset asset;
        asset.name = entry.value(QStringLiteral("name")).toString().trimmed();
        asset.url = entry.value(QStringLiteral("url")).toString().trimmed();
        asset.sha256 = entry.value(QStringLiteral("sha256")).toString().trimmed().toLower();
        asset.size = entry.value(QStringLiteral("size")).toInteger(-1);
        if (asset.name.isEmpty() || asset.url.isEmpty() || asset.size < 0
            || !isSha256Hex(asset.sha256)) {
            return std::nullopt;
        }
        manifest.assets.append(asset);
    }
    return manifest;
}

int compareVersions(const QString &a, const QString &b)
{
    const QVector<long long> left = versionParts(a);
    const QVector<long long> right = versionParts(b);
    const int count = qMax(left.size(), right.size());
    for (int i = 0; i < count; ++i) {
        const long long l = i < left.size() ? left.at(i) : 0;
        const long long r = i < right.size() ? right.at(i) : 0;
        if (l < r) {
            return -1;
        }
        if (l > r) {
            return 1;
        }
    }
    return 0;
}

std::optional<UpdateAsset> chooseUpdateAsset(const UpdateManifest &manifest,
                                             const QString &platformKey)
{
    QStringList preferences;
    if (platformKey == QStringLiteral("windows")) {
        preferences = {QStringLiteral("-windows-x64-setup.exe"),
                       QStringLiteral("-windows-x64.msi"),
                       QStringLiteral("-windows-x64-portable.zip")};
    } else if (platformKey == QStringLiteral("macos")) {
        preferences = {QStringLiteral("-macos-universal.dmg"),
                       QStringLiteral("-macos-universal-portable.zip")};
    } else if (platformKey == QStringLiteral("linux")) {
        preferences = {QStringLiteral("-linux-x86_64.AppImage"),
                       QStringLiteral("-linux-amd64.deb"),
                       QStringLiteral("-linux-x86_64.rpm"),
                       QStringLiteral("-linux-x86_64.tar.gz")};
    } else {
        return std::nullopt;
    }
    for (const QString &suffix : preferences) {
        for (const UpdateAsset &asset : manifest.assets) {
            if (asset.name.endsWith(suffix)) {
                return asset;
            }
        }
    }
    return std::nullopt;
}

QString updatePlatformKey()
{
#if defined(Q_OS_WIN)
    return QStringLiteral("windows");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("macos");
#else
    return QStringLiteral("linux");
#endif
}

} // namespace tmog
