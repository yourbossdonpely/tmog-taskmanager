#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>

#include <cstdint>
#include <optional>

namespace tmog {

enum class SmcDomain {
    CpuP,
    CpuE,
    Gpu,
    Ssd,
    Battery,
    Ignored,
};

enum class SmcKeyPolicy {
    Ignore,
    RetainCandidate,
    RequirePlausibleValue,
};

struct SmcDiscoveredKey
{
    quint32 code = 0;
    SmcDomain domain = SmcDomain::Ignored;
};

uint32_t smcFourCC(const char *name);
QString smcKeyName(uint32_t code);
SmcDomain smcDomainForKey(const QString &name);
SmcKeyPolicy smcDiscoveryPolicy(const QString &name, const QByteArray &type, quint32 dataSize);
std::optional<double> decodeSmcValue(const QByteArray &type, const QByteArray &bytes);
bool smcIsPlausibleDiscovery(double celsius);
bool smcIsPlausibleReading(double celsius);

struct SmcDomainMax
{
    bool present = false;
    double max = 0.0;
};
SmcDomainMax smcMax(const QVector<double> &values);

} // namespace tmog
