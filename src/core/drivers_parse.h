#pragma once

#include "core/drivers.h"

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

// Hardware-ID helpers shared by the PnP provider and the WU matcher.
QString normalizeHwid(const QString &id);
QString stripHwidRev(const QString &id);
bool isVirtualHwid(const QString &id);
QString firstRealHwid(const QStringList &ids);
QString pnpClassLabel(const QString &className);

// Registry driver dates look like "6-21-2006"; OLE automation dates count
// days since 1899-12-30. Both normalize to yyyy-MM-dd.
QString windowsDriverDateToIso(const QString &raw);
QString oleAutomationDateToIso(double days);

// Best matching offer per device, -1 when none. Matches on normalized
// hardware IDs with the revision stripped (&REV_.. varies by stepping).
QVector<int> matchWuOffers(const QVector<PnpDeviceInfo> &devices,
                           const QVector<WuDriverOffer> &offers);

// Column text for a matched offer: "Available", or "Older build" when the
// offered driver date is not newer than what is installed.
QString wuOfferState(const PnpDeviceInfo &device, const WuDriverOffer &offer);

// True for a bare published INF name (oem9.inf). Anything with a directory,
// an escape or a missing extension is rejected before any file is touched.
bool isSafeInfName(const QString &name);

} // namespace tmog
