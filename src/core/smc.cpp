#include "core/smc.h"

#include <cmath>
#include <cstring>

namespace tmog {

uint32_t smcFourCC(const char *name)
{
    uint32_t result = 0;
    for (int i = 0; i < 4; ++i) {
        result = (result << 8) | static_cast<uint8_t>(name[i]);
    }
    return result;
}

QString smcKeyName(uint32_t code)
{
    const char name[4] = {
        static_cast<char>((code >> 24) & 0xff),
        static_cast<char>((code >> 16) & 0xff),
        static_cast<char>((code >> 8) & 0xff),
        static_cast<char>(code & 0xff),
    };
    for (int i = 0; i < 4; ++i) {
        if (name[i] < 0x20 || name[i] > 0x7e) {
            return {};
        }
    }
    return QString::fromLatin1(name, 4);
}

SmcDomain smcDomainForKey(const QString &name)
{
    if (name.startsWith(QStringLiteral("Tp"))) {
        return SmcDomain::CpuP;
    }
    if (name.startsWith(QStringLiteral("Te"))) {
        return SmcDomain::CpuE;
    }
    if (name.startsWith(QStringLiteral("Tg"))) {
        return SmcDomain::Gpu;
    }
    if (name.startsWith(QStringLiteral("TH0"))) {
        return SmcDomain::Ssd;
    }
    if (name.startsWith(QStringLiteral("TB"))) {
        return SmcDomain::Battery;
    }
    return SmcDomain::Ignored;
}

int smcScalarBytes(const QByteArray &type)
{
    if (type == "flt ") {
        return 4;
    }
    if (type == "ioft") {
        return 8;
    }
    if (type == "ui16") {
        return 2;
    }
    if (type == "ui8 ") {
        return 1;
    }
    return -1;
}

SmcKeyPolicy smcDiscoveryPolicy(const QString &name, const QByteArray &type, quint32 dataSize)
{
    if (name.size() != 4 || !name.startsWith(QLatin1Char('T'))
        || name.startsWith(QStringLiteral("Ta0"))) {
        return SmcKeyPolicy::Ignore;
    }
    if (smcScalarBytes(type) < 0
        || static_cast<quint32>(smcScalarBytes(type)) != dataSize) {
        return SmcKeyPolicy::Ignore;
    }
    switch (smcDomainForKey(name)) {
    case SmcDomain::CpuP:
    case SmcDomain::CpuE:
    case SmcDomain::Gpu:
        return SmcKeyPolicy::RetainCandidate;
    case SmcDomain::Ssd:
    case SmcDomain::Battery:
        return SmcKeyPolicy::RequirePlausibleValue;
    case SmcDomain::Ignored:
        return SmcKeyPolicy::Ignore;
    }
    return SmcKeyPolicy::Ignore;
}

std::optional<double> decodeSmcValue(const QByteArray &type, const QByteArray &bytes)
{
    const int expected = smcScalarBytes(type);
    if (expected < 0 || bytes.size() != static_cast<qsizetype>(expected)) {
        return std::nullopt;
    }
    const auto *raw = reinterpret_cast<const uint8_t *>(bytes.constData());
    if (type == "flt ") {
        uint32_t bits = uint32_t(raw[0]) | (uint32_t(raw[1]) << 8) | (uint32_t(raw[2]) << 16)
            | (uint32_t(raw[3]) << 24);
        float value = 0.0f;
        std::memcpy(&value, &bits, sizeof(value));
        if (!std::isfinite(value)) {
            return std::nullopt;
        }
        return static_cast<double>(value);
    }
    if (type == "ioft") {
        uint64_t value = 0;
        for (int i = 7; i >= 0; --i) {
            value = (value << 8) | raw[i];
        }
        return static_cast<double>(value) / 65536.0;
    }
    if (type == "ui16") {
        return static_cast<double>((uint16_t(raw[0]) << 8) | raw[1]);
    }
    return static_cast<double>(raw[0]);
}

bool smcIsPlausibleDiscovery(double celsius)
{
    return celsius > 10.0 && celsius < 110.0;
}

bool smcIsPlausibleReading(double celsius)
{
    return celsius > 1.0 && celsius < 130.0;
}

SmcDomainMax smcMax(const QVector<double> &values)
{
    SmcDomainMax out;
    for (double value : values) {
        if (!out.present || value > out.max) {
            out.present = true;
            out.max = value;
        }
    }
    return out;
}

} // namespace tmog
