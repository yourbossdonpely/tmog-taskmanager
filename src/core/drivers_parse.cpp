#include "core/drivers_parse.h"

#include <QDateTime>
#include <QHash>
#include <QTimeZone>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

#include <cmath>

namespace tmog {

QVector<ProcModuleRow> parseProcModules(const QByteArray &data)
{
    QVector<ProcModuleRow> rows;
    const QStringList lines = QString::fromLatin1(data).split(QLatin1Char('\n'));
    for (const QString &raw : lines) {
        const QString line = raw.trimmed();
        if (line.isEmpty()) {
            continue;
        }
        // Format: name size refcount deps state address (deps may be "-").
        const QStringList fields = line.split(QRegularExpression(QStringLiteral("\\s+")));
        if (fields.size() < 6) {
            continue;
        }
        ProcModuleRow row;
        row.name = fields.at(0);
        bool sizeOk = false;
        row.sizeBytes = fields.at(1).toULongLong(&sizeOk);
        if (!sizeOk) {
            continue;
        }
        row.refCount = fields.at(2).toInt();
        row.dependencies = fields.at(3);
        row.state = fields.at(4);
        row.address = fields.at(5);
        rows.append(row);
    }
    return rows;
}

QVector<KextRow> parseKextTable(const QByteArray &data)
{
    QVector<KextRow> rows;
    // Index Refs Address Size Wired Name (Version) [UUID] <Linked Against>
    static const QRegularExpression pattern(
        QStringLiteral("^\\s*\\d+\\s+(\\d+)\\s+0x[0-9a-fA-F]+\\s+(0x[0-9a-fA-F]+|\\d+)\\s+"
                       "(0x[0-9a-fA-F]+|\\d+)\\s+(\\S+)\\s+\\(([^)]*)\\)"));
    // kmutil prints the UUID bare, older kextstat output wraps it in brackets.
    static const QRegularExpression uuidPattern(QStringLiteral(
        "([0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12})"));
    const QStringList lines = QString::fromLatin1(data).split(QLatin1Char('\n'));
    for (const QString &raw : lines) {
        const QRegularExpressionMatch match = pattern.match(raw);
        if (!match.hasMatch()) {
            continue;
        }
        KextRow row;
        row.refCount = match.captured(1).toInt();
        const QString size = match.captured(2);
        bool sizeOk = false;
        row.sizeBytes = size.startsWith(QStringLiteral("0x"))
            ? size.mid(2).toULongLong(&sizeOk, 16)
            : size.toULongLong(&sizeOk);
        if (!sizeOk) {
            row.sizeBytes = 0;
        }
        row.wired = match.captured(3) != QStringLiteral("0")
            && match.captured(3) != QStringLiteral("0x0");
        row.name = match.captured(4);
        row.version = match.captured(5);
        row.uuid = uuidPattern.match(raw).captured(1);
        if (!row.name.isEmpty()) {
            rows.append(row);
        }
    }
    return rows;
}

QString normalizeHwid(const QString &id)
{
    return id.toUpper().trimmed();
}

QString stripHwidRev(const QString &id)
{
    static const QRegularExpression rev(QStringLiteral("&REV_[0-9A-F]+"),
                                                      QRegularExpression::CaseInsensitiveOption);
    QString out = id;
    return out.remove(rev);
}

bool isVirtualHwid(const QString &id)
{
    // Enumerated roots that never have a downloadable package; any other
    // BUS\... id identifies real hardware.
    static const QRegularExpression virtualRoot(
        QStringLiteral("^(ROOT|SW|SWD|HTREE|STORAGE\\\\VOLUME|DISPLAY\\\\DEFAULT)\\\\"),
        QRegularExpression::CaseInsensitiveOption);
    return virtualRoot.match(id).hasMatch();
}

QString firstRealHwid(const QStringList &ids)
{
    for (const QString &id : ids) {
        if (id.contains(QLatin1Char('\\')) && !isVirtualHwid(id)) {
            return id;
        }
    }
    return {};
}

QString pnpClassLabel(const QString &className)
{
    static const QHash<QString, QString> labels = {
        {QStringLiteral("DISPLAY"), QStringLiteral("Display")},
        {QStringLiteral("NET"), QStringLiteral("Network")},
        {QStringLiteral("NETWORK"), QStringLiteral("Network")},
        {QStringLiteral("MEDIA"), QStringLiteral("Audio")},
        {QStringLiteral("HDC"), QStringLiteral("Storage controller")},
        {QStringLiteral("SCSIADAPTER"), QStringLiteral("Storage controller")},
        {QStringLiteral("USB"), QStringLiteral("USB")},
        {QStringLiteral("USBDEVICE"), QStringLiteral("USB device")},
        {QStringLiteral("USB4"), QStringLiteral("USB4")},
        {QStringLiteral("BLUETOOTH"), QStringLiteral("Bluetooth")},
        {QStringLiteral("SYSTEM"), QStringLiteral("Chipset / System")},
        {QStringLiteral("PROCESSOR"), QStringLiteral("Processor")},
        {QStringLiteral("CAMERA"), QStringLiteral("Camera")},
        {QStringLiteral("IMAGE"), QStringLiteral("Imaging")},
        {QStringLiteral("MOUSE"), QStringLiteral("Mouse")},
        {QStringLiteral("KEYBOARD"), QStringLiteral("Keyboard")},
        {QStringLiteral("BATTERY"), QStringLiteral("Power")},
        {QStringLiteral("FIRMWARE"), QStringLiteral("Firmware")},
        {QStringLiteral("SMARTCARD"), QStringLiteral("Smart card")},
        {QStringLiteral("PRINTER"), QStringLiteral("Printer")},
        {QStringLiteral("HIDCLASS"), QStringLiteral("Human interface")},
        {QStringLiteral("SECURITYDEVICES"), QStringLiteral("Security device")},
        {QStringLiteral("MONITOR"), QStringLiteral("Monitor")},
        {QStringLiteral("BIOMETRIC"), QStringLiteral("Biometric")},
        {QStringLiteral("COMPUTEACCELERATOR"), QStringLiteral("Compute accelerator")},
        {QStringLiteral("DISKDRIVE"), QStringLiteral("Disk drive")},
        {QStringLiteral("MTD"), QStringLiteral("Memory technology")},
        {QStringLiteral("PRINTQUEUE"), QStringLiteral("Print queue")},
        {QStringLiteral("SOFTWAREDEVICE"), QStringLiteral("Software device")},
        {QStringLiteral("SOFTWARECOMPONENT"), QStringLiteral("Software component")},
        {QStringLiteral("AUDIOPROCESSINGOBJECT"), QStringLiteral("Audio processing")},
        {QStringLiteral("AUDIOENDPOINT"), QStringLiteral("Audio endpoint")},
        {QStringLiteral("VOLUME"), QStringLiteral("Volume")},
        {QStringLiteral("VOLUMESNAPSHOT"), QStringLiteral("Volume snapshot")},
        {QStringLiteral("DELLINSTRUMENTATION"), QStringLiteral("Dell instrumentation")},
    };
    const QString key = className.toUpper();
    const auto it = labels.constFind(key);
    if (it != labels.constEnd()) {
        return it.value();
    }
    if (key.isEmpty()) {
        return {};
    }
    return key.left(1) + key.mid(1).toLower();
}

QString windowsDriverDateToIso(const QString &raw)
{
    static const QRegularExpression pattern(QStringLiteral("^(\\d{1,2})-(\\d{1,2})-(\\d{4})$"));
    const QString trimmed = raw.trimmed();
    const QRegularExpressionMatch match = pattern.match(trimmed);
    if (!match.hasMatch()) {
        return trimmed;
    }
    return QStringLiteral("%1-%2-%3")
        .arg(match.captured(3))
        .arg(match.captured(1).rightJustified(2, QLatin1Char('0')))
        .arg(match.captured(2).rightJustified(2, QLatin1Char('0')));
}

QString oleAutomationDateToIso(double days)
{
    if (!std::isfinite(days) || days <= 0.0) {
        return {};
    }
    // DATE 25569.0 is 1970-01-01; a zero date means the property is missing.
    const qint64 ms = static_cast<qint64>((days - 25569.0) * 86400000.0);
    return QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::utc()).date().toString(Qt::ISODate);
}

namespace {

QSet<QString> hwidKeySet(const QStringList &ids)
{
    QSet<QString> keys;
    for (const QString &id : ids) {
        const QString key = normalizeHwid(stripHwidRev(id));
        if (!key.isEmpty()) {
            keys.insert(key);
        }
    }
    return keys;
}

} // namespace

QVector<int> matchWuOffers(const QVector<PnpDeviceInfo> &devices,
                           const QVector<WuDriverOffer> &offers)
{
    QVector<QSet<QString>> offerKeys;
    offerKeys.reserve(offers.size());
    for (const WuDriverOffer &offer : offers) {
        offerKeys.append(hwidKeySet(offer.hardwareIds));
    }
    QVector<int> out;
    out.reserve(devices.size());
    for (const PnpDeviceInfo &device : devices) {
        int hit = -1;
        const QSet<QString> own = hwidKeySet(device.hardwareIds);
        if (!own.isEmpty()) {
            for (int i = 0; i < offerKeys.size(); ++i) {
                if (!offerKeys.at(i).isEmpty() && own.intersects(offerKeys.at(i))) {
                    hit = i;
                    break;
                }
            }
        }
        out.append(hit);
    }
    return out;
}

QString wuOfferState(const PnpDeviceInfo &device, const WuDriverOffer &offer)
{
    const QDate installed = QDate::fromString(device.date, Qt::ISODate);
    const QDate offered = QDate::fromString(offer.date, Qt::ISODate);
    if (installed.isValid() && offered.isValid() && offered <= installed) {
        return QStringLiteral("Older build");
    }
    return QStringLiteral("Available");
}

bool isSafeInfName(const QString &name)
{
    static const QRegularExpression pattern(QStringLiteral("^[^\\\\/:*?\"<>|]+\\.inf$"),
                                            QRegularExpression::CaseInsensitiveOption);
    return pattern.match(name).hasMatch();
}

} // namespace tmog
