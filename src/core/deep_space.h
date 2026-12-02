#pragma once

#include <QString>
#include <QVector>

#include <atomic>
#include <functional>

namespace tmog {

struct DiskSpaceEntry
{
    QString name;
    QString path;
    bool directory = false;
    quint64 bytes = 0;
};

struct DeepSpaceResult
{
    QString root;
    quint64 totalBytes = 0;
    quint64 fileCount = 0;
    quint64 folderCount = 0;
    quint64 skippedCount = 0; // symlinks and unreadable entries
    QVector<DiskSpaceEntry> largest; // root folders and the largest files, by size
    bool cancelled = false;
    QString error; // empty when the scan completed
    qint64 durationMs = 0;
};

using DeepSpaceProgress =
    std::function<void(quint64 bytes, quint64 files, const QString &currentDir)>;

// Recursive, cancellable disk usage scan. Symlinks are never followed, the walk
// stops at maxDepth, and only the `keep` largest entries are retained. Reads
// fail soft: an unreadable subtree is counted and skipped, never fatal.
DeepSpaceResult scanDeepSpace(const QString &root,
                              const std::atomic_bool *cancel = nullptr,
                              const DeepSpaceProgress &progress = {},
                              int keep = 120,
                              int maxDepth = 24);

} // namespace tmog
