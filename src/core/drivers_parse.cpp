#include "core/drivers_parse.h"

#include <QRegularExpression>
#include <QStringList>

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

} // namespace tmog
