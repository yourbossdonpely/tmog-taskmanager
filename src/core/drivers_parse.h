#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>

namespace tmog {

// One module line from /proc/modules.
struct ProcModuleRow
{
    QString name;
    quint64 sizeBytes = 0;
    int refCount = 0;
    QString dependencies;
    QString state; // Live, Loading, Unloading
    QString address;
};

// One row from `kmutil showloaded` or `kextstat`.
struct KextRow
{
    QString name;
    QString version;
    QString uuid;
    quint64 sizeBytes = 0;
    int refCount = 0;
    bool wired = false;
};

QVector<ProcModuleRow> parseProcModules(const QByteArray &data);
QVector<KextRow> parseKextTable(const QByteArray &data);

} // namespace tmog
