#include "core/deep_space.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>

#include <algorithm>

namespace tmog {

namespace {

constexpr int kProgressEvery = 512;

struct WalkState
{
    const std::atomic_bool *cancel = nullptr;
    const DeepSpaceProgress *progress = nullptr;
    QVector<DiskSpaceEntry> rootFolders;
    QVector<DiskSpaceEntry> files;
    quint64 totalBytes = 0;
    quint64 fileCount = 0;
    quint64 folderCount = 0;
    quint64 skippedCount = 0;
    quint64 visited = 0;
    QString currentDir;
    int keep = 120;
    int maxDepth = 24;
    bool cancelled = false;

    bool stopRequested()
    {
        if (cancelled) {
            return true;
        }
        if (cancel != nullptr && cancel->load(std::memory_order_relaxed)) {
            cancelled = true;
        }
        return cancelled;
    }

    void tick()
    {
        ++visited;
        if (visited % kProgressEvery != 0) {
            return;
        }
        if (progress != nullptr && *progress) {
            (*progress)(totalBytes, fileCount, currentDir);
        }
    }

    // Keeps memory bounded on very large trees: when the candidate list grows
    // past twice the requested size, drop the smaller half.
    void prune()
    {
        if (files.size() <= keep * 4) {
            return;
        }
        std::partial_sort(files.begin(),
                          files.begin() + keep * 2,
                          files.end(),
                          [](const DiskSpaceEntry &a, const DiskSpaceEntry &b) {
                              return a.bytes > b.bytes;
                          });
        files.resize(keep * 2);
    }
};

quint64 walk(const QString &path, int depth, WalkState &state)
{
    if (state.stopRequested() || depth > state.maxDepth) {
        return 0;
    }
    QDir dir(path);
    if (!dir.exists()) {
        return 0;
    }
    const QFileInfoList entries =
        dir.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoSymLinks | QDir::NoDotAndDotDot);
    quint64 subtotal = 0;
    for (const QFileInfo &entry : entries) {
        if (state.stopRequested()) {
            return subtotal;
        }
        state.tick();
        if (entry.isSymLink()) {
            ++state.skippedCount;
            continue;
        }
        if (entry.isDir()) {
            ++state.folderCount;
            const QString childPath = entry.absoluteFilePath();
            state.currentDir = childPath;
            const quint64 childBytes = walk(childPath, depth + 1, state);
            subtotal += childBytes;
            if (depth == 0) {
                DiskSpaceEntry folder;
                folder.name = entry.fileName();
                folder.path = childPath;
                folder.directory = true;
                folder.bytes = childBytes;
                state.rootFolders.append(folder);
            }
            continue;
        }
        if (!entry.isFile()) {
            continue;
        }
        const qint64 size = entry.size();
        if (size < 0) {
            ++state.skippedCount;
            continue;
        }
        ++state.fileCount;
        const quint64 bytes = static_cast<quint64>(size);
        subtotal += bytes;
        DiskSpaceEntry file;
        file.name = entry.fileName();
        file.path = entry.absoluteFilePath();
        file.bytes = bytes;
        state.files.append(file);
        state.prune();
    }
    return subtotal;
}

} // namespace

DeepSpaceResult scanDeepSpace(const QString &root,
                              const std::atomic_bool *cancel,
                              const DeepSpaceProgress &progress,
                              int keep,
                              int maxDepth)
{
    QElapsedTimer timer;
    timer.start();

    DeepSpaceResult result;
    result.root = root;
    const QFileInfo info(root);
    if (root.isEmpty() || !info.exists() || !info.isDir()) {
        result.error = QStringLiteral("Choose an existing folder to scan");
        result.durationMs = timer.elapsed();
        return result;
    }
    if (maxDepth < 1) {
        maxDepth = 1;
    }

    WalkState state;
    state.cancel = cancel;
    state.progress = &progress;
    state.keep = qMax(1, keep);
    state.maxDepth = maxDepth;
    state.currentDir = info.absoluteFilePath();
    result.totalBytes = walk(info.absoluteFilePath(), 0, state);

    result.fileCount = state.fileCount;
    result.folderCount = state.folderCount;
    result.skippedCount = state.skippedCount;
    result.cancelled = state.cancelled;

    std::sort(state.rootFolders.begin(),
              state.rootFolders.end(),
              [](const DiskSpaceEntry &a, const DiskSpaceEntry &b) { return a.bytes > b.bytes; });
    std::sort(state.files.begin(),
              state.files.end(),
              [](const DiskSpaceEntry &a, const DiskSpaceEntry &b) { return a.bytes > b.bytes; });
    if (state.files.size() > state.keep) {
        state.files.resize(state.keep);
    }
    result.largest = state.rootFolders;
    result.largest += state.files;
    std::sort(result.largest.begin(),
              result.largest.end(),
              [](const DiskSpaceEntry &a, const DiskSpaceEntry &b) { return a.bytes > b.bytes; });

    result.durationMs = timer.elapsed();
    if (progress) {
        progress(result.totalBytes, result.fileCount, QString());
    }
    return result;
}

} // namespace tmog
