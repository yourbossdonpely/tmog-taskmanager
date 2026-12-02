#pragma once

#include <QString>
#include <QVector>

namespace tmog {

struct DriverInfo
{
    QString name;
    QString displayName;
    QString version;
    QString publisher;
    QString state; // running, stopped, loaded, live
    QString startType; // boot, system, auto, manual, disabled, or the module state
    QString path;
    QString signature; // empty when the platform cannot report it
    QString detail; // size, references, dependencies or UUID
};

// Enumerates the drivers loaded or registered on this machine. Blocking; call
// it from a worker thread. A platform that cannot enumerate reports the reason
// in `error` and returns an empty list.
QVector<DriverInfo> enumerateDrivers(QString &error);

} // namespace tmog
