#pragma once

#include <QString>
#include <QStringList>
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

#ifdef Q_OS_WIN
// Membership-based signature verdict for one driver file: embedded PKCS#7 or
// a system catalog holding the file hash both read as Signed. Display only,
// never a trust decision. Empty path yields an empty state.
struct DriverSignature
{
    QString state;
    QString kind;
};

DriverSignature verifyDriverSignature(const QString &path);
#endif

// One present PnP device with its installed driver metadata: the device-
// centric view next to the service-centric DriverInfo above. Windows only;
// other platforms report an error from the enumerator.
struct PnpDeviceInfo
{
    QString instanceId;
    QString name;
    QString className; // upper-case setup class, e.g. DISPLAY
    QString status; // OK, Error or Unknown
    int problem = 0; // CM problem code, 0 = none
    QString provider;
    QString version;
    QString date; // yyyy-MM-dd when parseable
    QString inf;
    QStringList hardwareIds;
};

QVector<PnpDeviceInfo> enumeratePnpDevices(QString &error);

// One driver update offered by Windows Update. WU carries driver dates, not
// versions (wuapi.h exposes no DriverVerVersion), so freshness compares
// dates: see wuOfferState in drivers_parse.h.
struct WuDriverOffer
{
    QString title;
    QString driverClass;
    QString provider;
    QString date; // yyyy-MM-dd when parseable
    qint64 sizeBytes = 0;
    QStringList hardwareIds;
};

// Online search of the Microsoft Update service for not-installed,
// non-hidden driver updates. Slow (tens of seconds); call it from a worker
// thread. Empty with an empty error means simply no offers.
QVector<WuDriverOffer> queryWuDriverOffers(QString &error);

// Result of a single-package driver backup: the published INF plus its whole
// DriverStore package, copied so the package can be reinstalled later.
struct DriverBackupResult
{
    QString path;
    int fileCount = 0;
    qint64 sizeBytes = 0;
};

// Copies one driver package (named by its published INF, e.g. oem9.inf) into
// a timestamped folder under destDir. Slow for large packages; call it from a
// worker thread. Windows only; other platforms report an error.
DriverBackupResult backupDriverPackage(const QString &infName,
                                       const QString &destDir,
                                       QString &error);

} // namespace tmog
