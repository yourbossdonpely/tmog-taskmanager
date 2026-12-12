#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>

#include <optional>

namespace tmog {

struct UpdateAsset
{
    QString name;
    QString url;
    QString sha256;
    qint64 size = 0;
};

struct UpdateManifest
{
    QString version;
    QString tag;
    QString channel;
    QString publishedAt;
    QVector<UpdateAsset> assets;
};

// Parses a release latest.json manifest (schema 1). Returns nullopt on any
// structural problem: wrong schema/kind/product, missing version, empty or
// malformed asset entries (name, url, 64-char hex sha256, size).
std::optional<UpdateManifest> parseUpdateManifest(const QByteArray &data);

// Numeric dotted comparison: -1, 0 or 1. A leading "v" is ignored, missing
// components count as zero, non-numeric components count as zero.
int compareVersions(const QString &a, const QString &b);

// Pick the asset to download for a platform key ("windows", "macos",
// "linux"): installer first, then the other packages for that platform.
std::optional<UpdateAsset> chooseUpdateAsset(const UpdateManifest &manifest,
                                             const QString &platformKey);

QString updatePlatformKey();

} // namespace tmog
