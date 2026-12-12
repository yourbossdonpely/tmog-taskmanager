#include "core/app_actions.h"
#include "core/audit.h"
#include "core/benchmark.h"
#include "core/deep_space.h"
#include "core/drivers.h"
#include "core/drivers_parse.h"
#include "core/flight_recorder.h"
#include "core/metrics.h"
#include "core/service_actions.h"
#include "core/metrics_parse.h"
#include "core/smc.h"
#include "core/process_actions.h"
#include "core/startup_actions.h"
#include "core/updater.h"
#include <QDir>
#include <QStandardPaths>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
#include "core/settings.h"
#include "core/version.h"
#include "ui/history_chart.h"
#include "ui/nav_delegate.h"
#include "ui/reading_style.h"
#include "ui/summary_page.h"
#include "ui/theme.h"

#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QProcess>
#include <QTemporaryDir>
#include <QTextStream>
#include <QThread>

#include <atomic>
#include <cstdio>

namespace {

int failures = 0;

void check(bool condition, const char *expression, const char *file, int line)
{
    if (condition) {
        return;
    }
    std::fprintf(stderr, "FAIL %s:%d: %s\n", file, line, expression);
    ++failures;
}

#define CHECK(expression) check((expression), #expression, __FILE__, __LINE__)

void testSettingsRoundTrip(const QString &directory)
{
    const QString path = directory + QStringLiteral("/settings.json");

    tmog::Settings settings(path);
    CHECK(settings.getString(QStringLiteral("appearance/theme")) == QStringLiteral("glass"));
    CHECK(settings.getInt(QStringLiteral("appearance/text_scale")) == 100);
    CHECK(settings.getInt(QStringLiteral("sampling/refresh_ms")) == 1000);
    CHECK(settings.getBool(QStringLiteral("navigation/collapsed")) == false);

    settings.set(QStringLiteral("appearance/theme"), QStringLiteral("green"));
    settings.set(QStringLiteral("appearance/text_scale"), 150);
    settings.set(QStringLiteral("custom/future_key"),
                 QJsonObject{{QStringLiteral("keep"), true}});
    CHECK(settings.save());
    CHECK(QFile::exists(path));

    tmog::Settings loaded(path);
    CHECK(loaded.load());
    CHECK(loaded.getString(QStringLiteral("appearance/theme")) == QStringLiteral("green"));
    CHECK(loaded.getInt(QStringLiteral("appearance/text_scale")) == 150);
    CHECK(loaded.getBool(QStringLiteral("custom/future_key/keep")) == false);
    CHECK(loaded.getString(QStringLiteral("sampling/refresh_ms")).isEmpty());
    CHECK(loaded.getInt(QStringLiteral("sampling/refresh_ms")) == 1000);
}

void testCorruptSettingsDoNotCrash(const QString &directory)
{
    const QString path = directory + QStringLiteral("/corrupt.json");
    QFile file(path);
    CHECK(file.open(QIODevice::WriteOnly | QIODevice::Text));
    QTextStream(&file) << "this is not json";
    file.close();

    tmog::Settings settings(path);
    CHECK(!settings.load());
    CHECK(settings.getString(QStringLiteral("appearance/theme")) == QStringLiteral("glass"));
}

void testThemes()
{
    const auto &all = tmog::ui::themes();
    CHECK(all.size() == 8);
    CHECK(tmog::ui::themeIds().size() == 8);
    CHECK(tmog::ui::themeNames().size() == 8);
    CHECK(tmog::ui::themes().front().id == QStringLiteral("glass"));
    CHECK(tmog::ui::themeById(QStringLiteral("missing")).id == QStringLiteral("glass"));

    const QString sheet = tmog::ui::styleSheet(tmog::ui::themeById(QStringLiteral("dark")), 100);
    CHECK(sheet.contains(QStringLiteral("qlineargradient")));
    CHECK(sheet.contains(QStringLiteral("14px")));
    CHECK(sheet.contains(QStringLiteral("#6f8fde")));
    CHECK(!sheet.contains(QStringLiteral("@surface")));

    const QString large = tmog::ui::styleSheet(tmog::ui::themeById(QStringLiteral("clear")), 200);
    CHECK(large.contains(QStringLiteral("56px")));
    CHECK(tmog::ui::themeById(QStringLiteral("clear")).id == QStringLiteral("glass"));

    const auto &glass = tmog::ui::themeById(QStringLiteral("glass"));
    CHECK(glass.dark == false);
    CHECK(glass.text.name() == QStringLiteral("#1d1d1f"));
    CHECK(glass.accent.name() == QStringLiteral("#0a84ff"));
    const QString glassSheet = tmog::ui::styleSheet(glass, 100);
    CHECK(glassSheet.contains(QStringLiteral("qlineargradient")));
    CHECK(glassSheet.contains(QStringLiteral("border-radius: 18px")));
}

void testIdentity()
{
    CHECK(tmog::productName() == QStringLiteral("TaskManagerOG by Don PELY"));
    CHECK(!tmog::version().isEmpty());
    CHECK(tmog::versionLine().startsWith(tmog::productName()));
}

void testReadingStates()
{
    using tmog::Availability;
    using tmog::Reading;

    CHECK(tmog::ui::readingStateText(Reading::available(42.0)) == QStringLiteral("LIVE"));
    CHECK(tmog::ui::readingStateText(Reading::pending(QStringLiteral("first delta")))
          == QStringLiteral("SAMPLING"));
    CHECK(tmog::ui::readingStateText(Reading::unavailable(QStringLiteral("no sensor")))
          == QStringLiteral("UNAVAILABLE"));
    CHECK(tmog::ui::readingStateText(Reading::denied(QStringLiteral("no permission")))
          == QStringLiteral("DENIED"));

    const Reading pending = Reading::pending(QStringLiteral("first delta"));
    const Reading available = Reading::available(12.0);
    CHECK(tmog::ui::combineReadings(pending, available).state == Availability::Pending);
    CHECK(tmog::ui::combineReadings(available, pending).state == Availability::Pending);
    CHECK(tmog::ui::combineReadings(Reading::unavailable(QStringLiteral("failed")), pending).state
          == Availability::Unavailable);
    CHECK(tmog::ui::combineReadings(available, Reading::denied(QStringLiteral("denied"))).state
          == Availability::Denied);
}

void testMetricsMath()
{
    const auto half = tmog::percentage(50, 100);
    CHECK(half.has_value());
    CHECK(half && qAbs(*half - 50.0) < 0.001);
    CHECK(!tmog::percentage(1, 0).has_value());
    CHECK(tmog::percentage(200, 100).value() == 100.0);

    const auto rate = tmog::counterRate(2000, 1000, 2.0);
    CHECK(rate.has_value());
    CHECK(rate && qAbs(*rate - 500.0) < 0.001);
    CHECK(!tmog::counterRate(999, 1000, 1.0).has_value());
    CHECK(!tmog::counterRate(2000, 1000, 0.0).has_value());

    CHECK(tmog::formatBytes(0) == QStringLiteral("0 B"));
    CHECK(tmog::formatBytes(1023) == QStringLiteral("1023 B"));
    CHECK(tmog::formatBytes(1024) == QStringLiteral("1.0 KiB"));
    CHECK(tmog::formatBytes(1536) == QStringLiteral("1.5 KiB"));
    CHECK(tmog::formatBytes(1024ULL * 1024 * 1024) == QStringLiteral("1.0 GiB"));
    CHECK(tmog::formatRate(1536) == QStringLiteral("1.5 KiB/s"));
    CHECK(tmog::formatRate(0) == QStringLiteral("0 B/s"));
    CHECK(tmog::formatPercent(0) == QStringLiteral("0%"));
    CHECK(tmog::formatPercent(4.5) == QStringLiteral("4.5%"));
    CHECK(tmog::formatPercent(42.6) == QStringLiteral("43%"));
    CHECK(tmog::formatPercent(150) == QStringLiteral("100%"));
    CHECK(tmog::formatRatio(0.25) == QStringLiteral("0.25×"));
    CHECK(tmog::formatRatio(1.4) == QStringLiteral("1.40×"));
    CHECK(tmog::formatRatio(12.3) == QStringLiteral("12.3×"));
    CHECK(tmog::formatRatio(-1.0) == QStringLiteral("—"));
    CHECK(tmog::formatTemp(37.567) == QStringLiteral("37.6°C"));
    CHECK(tmog::formatWatts(0.5) == QStringLiteral("0.5 W"));
    CHECK(tmog::formatWatts(111.4) == QStringLiteral("111 W"));
    CHECK(tmog::formatWatts(-1.0) == QStringLiteral("—"));
    CHECK(tmog::formatMHz(1380.4) == QStringLiteral("1380 MHz"));
    CHECK(tmog::formatMHz(-1.0) == QStringLiteral("—"));
    CHECK(tmog::formatDuration(45000) == QStringLiteral("45s"));
    CHECK(tmog::formatDuration(754000) == QStringLiteral("12m 34s"));
    CHECK(tmog::formatDuration(11520000) == QStringLiteral("3h 12m"));
    CHECK(tmog::formatDuration(183600000) == QStringLiteral("2d 3h"));
    CHECK(tmog::formatDuration(-1) == QStringLiteral("—"));
    CHECK(tmog::formatCpuTime(61000) == QStringLiteral("0:01:01"));
    CHECK(tmog::formatCpuTime(3723000) == QStringLiteral("1:02:03"));
    CHECK(tmog::formatStartTime(0) == QStringLiteral("—"));
    CHECK(!tmog::formatStartTime(1700000000000LL).isEmpty());
}

void testProcParsers()
{
    tmog::CpuTimes cpu;
    CHECK(tmog::parseProcStat(
        QByteArrayLiteral("cpu  100 10 50 800 30 5 5 0 0 0\n"
                          "cpu0 50 5 25 400 15 2 3 0 0 0\n"),
        cpu));
    CHECK(cpu.user == 100);
    CHECK(cpu.total() == 1000);
    CHECK(cpu.idleTotal() == 830);
    CHECK(cpu.busy() == 170);

    QVector<tmog::CpuTimes> cores;
    CHECK(tmog::parseProcStatCores(
        QByteArrayLiteral("cpu  100 10 50 800 30 5 5 0 0 0\n"
                          "cpu0 50 5 25 400 15 2 3 0 0 0\n"
                          "cpu1 50 5 25 400 15 3 2 0 0 0\n"
                          "intr 12345\n"),
        cores));
    CHECK(cores.size() == 2);
    CHECK(cores.at(0).user == 50);
    CHECK(cores.at(0).total() == 500);
    CHECK(cores.at(1).idleTotal() == 415);

    QVector<tmog::CpuTimes> aggregateOnly;
    CHECK(!tmog::parseProcStatCores(QByteArrayLiteral("cpu  1 2 3 4\n"), aggregateOnly));
    CHECK(aggregateOnly.isEmpty());

    tmog::MemInfo memory;
    CHECK(tmog::parseMeminfo(
        QByteArrayLiteral("MemTotal: 1000 kB\n"
                          "MemFree: 100 kB\n"
                          "MemAvailable: 400 kB\n"
                          "Buffers: 50 kB\n"
                          "Cached: 150 kB\n"),
        memory));
    CHECK(memory.totalBytes == 1000ULL * 1024);
    CHECK(memory.availableBytes == 400ULL * 1024);

    tmog::MemInfo fallback;
    CHECK(tmog::parseMeminfo(
        QByteArrayLiteral("MemTotal: 1000 kB\nMemFree: 100 kB\nBuffers: 50 kB\nCached: 150 kB\n"),
        fallback));
    CHECK(fallback.availableBytes == 300ULL * 1024);

    tmog::NetCounters network;
    CHECK(tmog::parseNetDev(
        QByteArrayLiteral("Inter-|   Receive                                                |  Transmit\n"
                          " face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier compressed\n"
                          "    lo: 999 1 0 0 0 0 0 0 999 1 0 0 0 0 0 0\n"
                          "  eth0: 1000 10 0 0 0 0 0 0 2000 20 0 0 0 0 0 0\n"),
        network));
    CHECK(network.receiveBytes == 1000);
    CHECK(network.transmitBytes == 2000);

    tmog::NetCounters empty;
    CHECK(!tmog::parseNetDev(QByteArrayLiteral("no interfaces\n"), empty));

    tmog::ProcPressure pressure;
    CHECK(tmog::parseProcPressure(
        QByteArrayLiteral("cpu 1 2 3 4\nprocs_running 3\nprocs_blocked 2\n"),
        pressure));
    CHECK(pressure.running == 3);
    CHECK(pressure.blocked == 2);
    CHECK(!tmog::parseProcPressure(QByteArrayLiteral("cpu 1 2 3 4\n"), pressure));
}

void testMemoryTaxonomy()
{
    tmog::TaxonomyInput input;
    input.pageSize = 1024;
    input.totalRam = 200 * 1024;
    input.wirePages = 10;
    input.compressorPages = 20;
    input.internalPages = 50;
    input.purgeablePages = 5;
    input.externalPages = 30;
    input.swapUsed = 7 * 1024;

    const tmog::MemoryTaxonomy taxonomy = tmog::computeMemoryTaxonomy(input);
    CHECK(taxonomy.wiredBytes == 10 * 1024);
    CHECK(taxonomy.compressedBytes == 20 * 1024);
    CHECK(taxonomy.appBytes == 45 * 1024);
    CHECK(taxonomy.cachedBytes == 35 * 1024);
    CHECK(taxonomy.swapBytes == 7 * 1024);
    CHECK(taxonomy.freeBytes == 90 * 1024);
    CHECK(taxonomy.wiredBytes + taxonomy.appBytes + taxonomy.compressedBytes
              + taxonomy.cachedBytes + taxonomy.freeBytes
          == taxonomy.totalBytes);

    tmog::TaxonomyInput crowded = input;
    crowded.totalRam = 100 * 1024;
    const tmog::MemoryTaxonomy scaled = tmog::computeMemoryTaxonomy(crowded);
    CHECK(scaled.freeBytes == 0);
    CHECK(scaled.wiredBytes + scaled.appBytes + scaled.compressedBytes + scaled.cachedBytes
          == scaled.totalBytes);

    const tmog::MemoryTaxonomy empty = tmog::computeMemoryTaxonomy(tmog::TaxonomyInput{});
    CHECK(empty.totalBytes == 0);
    CHECK(empty.freeBytes == 0);
    CHECK(!empty.complete);
    CHECK(taxonomy.complete);

    const tmog::MemoryTaxonomy bytes = tmog::finalizeTaxonomy(
        10 * 1024, 20 * 1024, 45 * 1024, 35 * 1024, 7 * 1024, 200 * 1024);
    CHECK(bytes.freeBytes == 90 * 1024);
    CHECK(bytes.complete);
    CHECK(bytes.wiredBytes + bytes.appBytes + bytes.compressedBytes + bytes.cachedBytes
              + bytes.freeBytes
          == bytes.totalBytes);
}

void testWindowsMemoryTaxonomy()
{
    tmog::WindowsMemoryInput input;
    input.totalPhys = 1000;
    input.availPhys = 400;
    input.standbyBytes = 150;
    input.modifiedBytes = 50;
    input.cacheBytes = 100;
    input.kernelNonpagedBytes = 60;
    input.compressedBytes = 30;
    input.pagefileUsagePct = 25.0;
    input.pagefileBytes = 2000;
    const tmog::MemoryTaxonomy taxonomy = tmog::computeWindowsMemoryTaxonomy(input);
    CHECK(taxonomy.complete);
    CHECK(taxonomy.totalBytes == 1000);
    CHECK(taxonomy.wiredBytes == 60);
    CHECK(taxonomy.compressedBytes == 30);
    CHECK(taxonomy.cachedBytes == 300);
    CHECK(taxonomy.appBytes == 360);
    CHECK(taxonomy.freeBytes == 250);
    CHECK(taxonomy.swapBytes == 500);
    CHECK(taxonomy.wiredBytes + taxonomy.appBytes + taxonomy.compressedBytes
              + taxonomy.cachedBytes + taxonomy.freeBytes
          == taxonomy.totalBytes);

    // Skewed counters (standby beyond available) scale instead of clipping.
    tmog::WindowsMemoryInput skewed = input;
    skewed.availPhys = 100;
    skewed.standbyBytes = 500;
    const tmog::MemoryTaxonomy scaled = tmog::computeWindowsMemoryTaxonomy(skewed);
    CHECK(scaled.complete);
    CHECK(scaled.freeBytes == 0);
    CHECK(scaled.wiredBytes + scaled.appBytes + scaled.compressedBytes + scaled.cachedBytes
          == scaled.totalBytes);

    // No pagefile, no swap.
    tmog::WindowsMemoryInput pageless = input;
    pageless.pagefileBytes = 0;
    CHECK(tmog::computeWindowsMemoryTaxonomy(pageless).swapBytes == 0);

    // Empty input stays incomplete.
    CHECK(!tmog::computeWindowsMemoryTaxonomy(tmog::WindowsMemoryInput{}).complete);
}

void testPressureIndex()
{
    using tmog::MemoryPressureLevel;
    constexpr quint64 GiB = 1024ULL * 1024 * 1024;

    const double worked = tmog::computePressureIndex(MemoryPressureLevel::Warning,
        2 * GiB,
        1 * GiB,
        18 * GiB,
        tmog::trendSignal(10'000'000.0));
    CHECK(worked > 39.0 && worked < 40.0);

    CHECK(tmog::computePressureIndex(MemoryPressureLevel::Normal, 0, 0, 18 * GiB, 0.0) == 0.0);
    const double worst = tmog::computePressureIndex(
        MemoryPressureLevel::Critical, 18 * GiB, 18 * GiB, 18 * GiB, 1.0);
    CHECK(worst > 99.99 && worst <= 100.0);

    CHECK(tmog::trendSignal(-5.0) == 0.0);
    CHECK(tmog::trendSignal(50'000'000.0) == 1.0);
    CHECK(tmog::trendSignal(500'000'000.0) == 1.0);

    CHECK(tmog::levelForIndex(0.0) == tmog::MemoryPressureLevel::Normal);
    CHECK(tmog::levelForIndex(33.0) == tmog::MemoryPressureLevel::Normal);
    CHECK(tmog::levelForIndex(33.1) == tmog::MemoryPressureLevel::Warning);
    CHECK(tmog::levelForIndex(66.0) == tmog::MemoryPressureLevel::Warning);
    CHECK(tmog::levelForIndex(66.1) == tmog::MemoryPressureLevel::Critical);
    CHECK(tmog::levelForIndex(100.0) == tmog::MemoryPressureLevel::Critical);
}

void testSmc()
{
    CHECK(tmog::smcFourCC("Tp01") == 0x54703031u);
    CHECK(tmog::smcKeyName(0x54703031u) == QStringLiteral("Tp01"));
    CHECK(tmog::smcKeyName(0x00112233u).isEmpty());

    using tmog::SmcKeyPolicy;
    CHECK(tmog::smcDiscoveryPolicy(QStringLiteral("Tp01"), QByteArray("flt "), 4)
          == SmcKeyPolicy::RetainCandidate);
    CHECK(tmog::smcDiscoveryPolicy(QStringLiteral("Te12"), QByteArray("flt "), 4)
          == SmcKeyPolicy::RetainCandidate);
    CHECK(tmog::smcDiscoveryPolicy(QStringLiteral("Tg05"), QByteArray("flt "), 4)
          == SmcKeyPolicy::RetainCandidate);
    CHECK(tmog::smcDiscoveryPolicy(QStringLiteral("TB0T"), QByteArray("flt "), 4)
          == SmcKeyPolicy::RequirePlausibleValue);
    CHECK(tmog::smcDiscoveryPolicy(QStringLiteral("TH0a"), QByteArray("flt "), 4)
          == SmcKeyPolicy::RequirePlausibleValue);
    CHECK(tmog::smcDiscoveryPolicy(QStringLiteral("TV01"), QByteArray("flt "), 4)
          == SmcKeyPolicy::Ignore);
    CHECK(tmog::smcDiscoveryPolicy(QStringLiteral("Ta01"), QByteArray("flt "), 4)
          == SmcKeyPolicy::Ignore);
    CHECK(tmog::smcDiscoveryPolicy(QStringLiteral("TfFF"), QByteArray("flt "), 4)
          == SmcKeyPolicy::Ignore);
    CHECK(tmog::smcDiscoveryPolicy(QStringLiteral("F0Ac"), QByteArray("flt "), 4)
          == SmcKeyPolicy::Ignore);
    CHECK(tmog::smcDiscoveryPolicy(QStringLiteral("Tp01"), QByteArray("flt "), 2)
          == SmcKeyPolicy::Ignore);
    CHECK(tmog::smcDiscoveryPolicy(QStringLiteral("Tp01"), QByteArray("fp2s"), 4)
          == SmcKeyPolicy::Ignore);
    CHECK(tmog::smcDiscoveryPolicy(QStringLiteral("Tp1"), QByteArray("flt "), 4)
          == SmcKeyPolicy::Ignore);

    const auto flt =
        tmog::decodeSmcValue(QByteArray("flt "), QByteArray::fromHex("00002a42"));
    CHECK(flt.has_value() && qAbs(*flt - 42.5) < 0.001);
    CHECK(!tmog::decodeSmcValue(QByteArray("flt "), QByteArray::fromHex("0000c07f")).has_value());
    const auto fixed =
        tmog::decodeSmcValue(QByteArray("ioft"), QByteArray::fromHex("0080010000000000"));
    CHECK(fixed.has_value() && qAbs(*fixed - 1.5) < 0.001);
    const auto u16 =
        tmog::decodeSmcValue(QByteArray("ui16"), QByteArray::fromHex("1234"));
    CHECK(u16.has_value() && *u16 == 4660.0);
    const auto u8 = tmog::decodeSmcValue(QByteArray("ui8 "), QByteArray::fromHex("2a"));
    CHECK(u8.has_value() && *u8 == 42.0);
    CHECK(!tmog::decodeSmcValue(QByteArray("flt "), QByteArray::fromHex("00002a")).has_value());
    CHECK(!tmog::decodeSmcValue(QByteArray("fp2s"), QByteArray::fromHex("00002a42")).has_value());

    CHECK(!tmog::smcIsPlausibleDiscovery(10.0));
    CHECK(tmog::smcIsPlausibleDiscovery(10.1));
    CHECK(tmog::smcIsPlausibleDiscovery(109.9));
    CHECK(!tmog::smcIsPlausibleDiscovery(110.0));
    CHECK(!tmog::smcIsPlausibleReading(1.0));
    CHECK(tmog::smcIsPlausibleReading(1.1));
    CHECK(tmog::smcIsPlausibleReading(129.9));
    CHECK(!tmog::smcIsPlausibleReading(130.0));

    CHECK(!tmog::smcMax({}).present);
    const auto peak = tmog::smcMax({21.5, 52.25, 40.0});
    CHECK(peak.present && peak.max == 52.25);
}

void testGpuClock()
{
    QByteArray raw;
    const auto u32le = [&](quint32 value) {
        raw.append(static_cast<char>(value & 0xff));
        raw.append(static_cast<char>((value >> 8) & 0xff));
        raw.append(static_cast<char>((value >> 16) & 0xff));
        raw.append(static_cast<char>((value >> 24) & 0xff));
    };
    u32le(0);
    u32le(0);
    u32le(300'000'000);
    u32le(800);
    u32le(600'000'000);
    u32le(900);
    const QVector<double> table = tmog::decodeGpuFreqTable(raw);
    CHECK(table.size() == 2);
    CHECK(table.at(0) == 300.0);
    CHECK(table.at(1) == 600.0);
    CHECK(tmog::decodeGpuFreqTable(QByteArray("short")).isEmpty());

    const QVector<tmog::GpuPState> states{
        {QStringLiteral("OFF"), 100},
        {QStringLiteral("P1"), 100},
        {QStringLiteral("P2"), 300},
    };
    const auto clock = tmog::gpuEffectiveMHz(table, states);
    CHECK(clock.has_value() && *clock == 525.0);

    const QVector<tmog::GpuPState> unnamed{
        {QStringLiteral("P1"), 90},
        {QStringLiteral("P9"), 10},
    };
    CHECK(!tmog::gpuEffectiveMHz(table, unnamed).has_value());
    const QVector<tmog::GpuPState> asleep{{QStringLiteral("OFF"), 100}};
    CHECK(!tmog::gpuEffectiveMHz(table, asleep).has_value());
    CHECK(!tmog::gpuEffectiveMHz({}, states).has_value());
}

void testHistoryAppend()
{
    using tmog::ui::TimedSample;
    QVector<TimedSample> history;
    tmog::ui::appendTimedSample(history, 1000, tmog::Reading::unavailable(QStringLiteral("x")));
    CHECK(history.isEmpty());
    tmog::ui::appendTimedSample(history, 1000, tmog::Reading::available(10.0));
    tmog::ui::appendTimedSample(history, 2000, tmog::Reading::pending(QStringLiteral("x")));
    tmog::ui::appendTimedSample(history, 3000, tmog::Reading::available(30.0));
    CHECK(history.size() == 2);
    CHECK(history.at(0).ms == 1000 && history.at(0).value == 10.0);
    CHECK(history.at(1).ms == 3000 && history.at(1).value == 30.0);
    tmog::ui::appendTimedSample(history, 61001, tmog::Reading::available(40.0));
    CHECK(history.size() == 2);
    CHECK(history.at(0).ms == 3000);
}

void testDiskStats()
{
    quint64 readBytes = 0;
    quint64 writeBytes = 0;
    CHECK(tmog::parseDiskStats(
        QByteArrayLiteral("   8       0 sda 100 0 2048 10 200 0 4096 20 0 0 0\n"
                          "   8       1 sda1 60 0 1024 5 100 0 2048 10 0 0 0\n"
                          "   7       0 loop0 10 0 99999 0 10 0 99999 0 0 0 0\n"
                          " 259       0 nvme0n1 50 0 1000 5 60 0 2000 6 0 0 0\n"
                          " 259       1 nvme0n1p1 40 0 800 4 50 0 1600 5 0 0 0\n"),
        readBytes, writeBytes));
    // Whole disks only: sda (2048+4096 sectors) + nvme0n1 (1000+2000).
    CHECK(readBytes == (2048ULL + 1000ULL) * 512ULL);
    CHECK(writeBytes == (4096ULL + 2000ULL) * 512ULL);

    CHECK(!tmog::parseDiskStats(QByteArrayLiteral("garbage\n"), readBytes, writeBytes));
    CHECK(!tmog::parseDiskStats(QByteArrayLiteral("   7       0 loop0 1 0 1 0 1 0 1 0 0 0 0\n"),
                                readBytes, writeBytes));
}

void testLinuxMemDetail()
{
    tmog::MemInfo memory;
    CHECK(tmog::parseMeminfo(
        QByteArrayLiteral("MemTotal: 8000 kB\n"
                          "MemAvailable: 3000 kB\n"
                          "AnonPages: 2000 kB\n"
                          "Shmem: 200 kB\n"
                          "Cached: 1500 kB\n"
                          "Buffers: 100 kB\n"
                          "SReclaimable: 300 kB\n"
                          "SUnreclaim: 150 kB\n"
                          "KernelStack: 20 kB\n"
                          "PageTables: 30 kB\n"
                          "Zswapped: 50 kB\n"
                          "SwapTotal: 4000 kB\n"
                          "SwapFree: 3500 kB\n"),
        memory));
    CHECK(memory.totalBytes == 8000ULL * 1024);
    CHECK(memory.anonBytes == 2000ULL * 1024);
    CHECK(memory.shmemBytes == 200ULL * 1024);
    CHECK(memory.cachedBytes == 1500ULL * 1024);
    CHECK(memory.buffersBytes == 100ULL * 1024);
    CHECK(memory.reclaimableBytes == 300ULL * 1024);
    CHECK(memory.unreclaimableBytes == 150ULL * 1024);
    CHECK(memory.kernelStackBytes == 20ULL * 1024);
    CHECK(memory.pageTablesBytes == 30ULL * 1024);
    CHECK(memory.zswappedBytes == 50ULL * 1024);
    CHECK(memory.swapTotalBytes == 4000ULL * 1024);
    CHECK(memory.swapFreeBytes == 3500ULL * 1024);
}

void testPressurePsi()
{
    const auto ok = tmog::parsePressureSomeAvg10(
        QByteArrayLiteral("some avg10=2.41 avg60=1.02 avg300=0.11 total=12345\n"
                          "full avg10=0.05 avg60=0.01 avg300=0.00 total=678\n"));
    CHECK(ok.has_value() && qAbs(*ok - 2.41) < 0.001);
    CHECK(!tmog::parsePressureSomeAvg10(QByteArrayLiteral("full avg10=0.05 total=1\n")).has_value());
    CHECK(!tmog::parsePressureSomeAvg10(QByteArrayLiteral("some avg10=oops total=1\n")).has_value());
    CHECK(!tmog::parsePressureSomeAvg10(QByteArrayLiteral("garbage\n")).has_value());
}

void testMemoryDetailLine()
{
    tmog::MetricsSnapshot snapshot;
    snapshot.memoryPercent = tmog::Reading::available(48.0, QStringLiteral("15.1 GiB of 31.7 GiB"));
    snapshot.memoryPressureIndex = tmog::Reading::available(39.5);
    snapshot.pressureLevel = tmog::MemoryPressureLevel::Warning;
    snapshot.memoryTaxonomy.complete = true;
    snapshot.memoryTaxonomy.swapBytes = 1024ULL * 1024 * 1024;
    CHECK(tmog::memoryDetailLine(snapshot)
          == QStringLiteral("15.1 GiB of 31.7 GiB · pressure 40 (warning) · swap 1.0 GiB"));

    tmog::MetricsSnapshot bare;
    bare.memoryPercent = tmog::Reading::unavailable(QStringLiteral("nope"));
    CHECK(tmog::memoryDetailLine(bare) == QStringLiteral("nope"));
}

void testTaxonomyFractions()
{
    tmog::MemoryTaxonomy taxonomy;
    taxonomy.complete = true;
    taxonomy.totalBytes = 1000;
    taxonomy.wiredBytes = 100;
    taxonomy.appBytes = 400;
    taxonomy.compressedBytes = 100;
    taxonomy.cachedBytes = 300;
    taxonomy.freeBytes = 100;
    const QVector<double> fractions = tmog::taxonomyFractions(taxonomy);
    CHECK(fractions.size() == 5);
    CHECK(qAbs(fractions.at(0) - 0.1) < 1e-9);
    CHECK(qAbs(fractions.at(1) - 0.4) < 1e-9);
    CHECK(qAbs(fractions.at(4) - 0.1) < 1e-9);
    double sum = 0.0;
    for (double fraction : fractions) {
        sum += fraction;
    }
    CHECK(qAbs(sum - 1.0) < 1e-9);

    tmog::MemoryTaxonomy incomplete;
    const QVector<double> zeros = tmog::taxonomyFractions(incomplete);
    CHECK(zeros.size() == 5 && zeros.at(0) == 0.0 && zeros.at(4) == 0.0);
}

void testProcessTracker()
{
    tmog::ProcessCpuTracker tracker;
    CHECK(!tracker.update(100, 1111, 5000, 100000).has_value());
    const auto half = tracker.update(100, 1111, 5500, 101000);
    CHECK(half.has_value() && qAbs(*half - 50.0) < 0.001);
    CHECK(!tracker.update(100, 2222, 100, 102000).has_value());
    CHECK(!tracker.update(100, 1111, 6000, 101000).has_value());
    CHECK(!tracker.update(100, 1111, 100, 103000).has_value());
    const auto after = tracker.update(100, 1111, 600, 104000);
    CHECK(after.has_value() && qAbs(*after - 50.0) < 0.001);
    CHECK(!tracker.update(200, 1, 0, 200000).has_value());
    const auto busy = tracker.update(200, 1, 3000, 201000);
    CHECK(busy.has_value() && qAbs(*busy - 300.0) < 0.001);
    CHECK(!tracker.update(300, 1, 0, 300000).has_value());
    CHECK(!tracker.update(300, 1, 500, 400000).has_value());
}

void testProcessActions()
{
    using tmog::ProcessAction;
    CHECK(!tmog::performProcessAction(0, 0, ProcessAction::ForceKill).ok);
    const quint32 self = static_cast<quint32>(QCoreApplication::applicationPid());
    CHECK(self != 0);
    CHECK(!tmog::performProcessAction(self, 0, ProcessAction::ForceKill).ok);
    CHECK(!tmog::performProcessAction(self, 0xDEADBEEFull, ProcessAction::End).ok);
    const auto missing = tmog::performProcessAction(4194303u, 1, ProcessAction::End);
    CHECK(!missing.ok && !missing.message.isEmpty());
    CHECK(!tmog::setProcessPriority(4194303u, 1, tmog::ProcessPriority::Low).ok);

    QProcess child;
#ifdef Q_OS_WIN
    child.start(QStringLiteral("cmd.exe"),
                {QStringLiteral("/c"), QStringLiteral("ping -n 30 127.0.0.1 >NUL")});
#else
    child.start(QStringLiteral("sleep"), {QStringLiteral("30")});
#endif
    CHECK(child.waitForStarted(5000));
    const qint64 childPid = child.processId();
    CHECK(childPid > 0);
    CHECK(!tmog::performProcessAction(static_cast<quint32>(childPid), 0, ProcessAction::End).ok);
    CHECK(child.state() != QProcess::NotRunning);

    QTemporaryDir actionHistoryDir;
    CHECK(actionHistoryDir.isValid());
    tmog::MetricsSampler sampler(
        actionHistoryDir.filePath(QStringLiteral("apphistory.json")));
    sampler.sample();
    QThread::msleep(300);
    const tmog::MetricsSnapshot snap = sampler.sample();
    quint64 token = 0;
    bool found = false;
    for (const tmog::ProcessInfo &process : snap.processes) {
        if (process.pid == static_cast<quint32>(childPid)) {
            token = process.startToken;
            found = true;
            break;
        }
    }
    CHECK(found);
    if (found) {
        const auto result =
            tmog::performProcessAction(static_cast<quint32>(childPid), token, ProcessAction::End);
        CHECK(result.ok);
        CHECK(child.waitForFinished(5000));
        CHECK(child.state() == QProcess::NotRunning);
    }
    if (child.state() != QProcess::NotRunning) {
        child.kill();
        child.waitForFinished(5000);
    }
}

void testCpuFreq()
{
    tmog::CpuFreq freq;
    CHECK(tmog::parseCpuinfoMHz(
        QByteArrayLiteral("processor\t: 0\n"
                          "model name\t: Test CPU @ 3.60GHz\n"
                          "cpu MHz\t\t: 2400.123\n"
                          "\n"
                          "processor\t: 1\n"
                          "model name\t: Test CPU @ 3.60GHz\n"
                          "cpu MHz\t\t: 3599.875\n"),
        freq));
    CHECK(freq.cores == 2);
    CHECK(qAbs(freq.maxMHz - 3599.875) < 0.001);
    CHECK(qAbs(freq.averageMHz - 2999.999) < 0.001);
    CHECK(freq.model == QByteArrayLiteral("Test CPU @ 3.60GHz"));

    tmog::CpuFreq empty;
    CHECK(!tmog::parseCpuinfoMHz(QByteArrayLiteral("processor\t: 0\n"), empty));
    CHECK(empty.cores == 0);
}

void testCpuTopology()
{
    tmog::CpuTopology topology;
    CHECK(tmog::parseCpuinfoTopology(
        QByteArrayLiteral("processor\t: 0\n"
                          "model name\t: Test CPU\n"
                          "cache size\t: 12288 KB\n"
                          "physical id\t: 0\n"
                          "core id\t\t: 0\n"
                          "\n"
                          "processor\t: 1\n"
                          "physical id\t: 0\n"
                          "core id\t\t: 1\n"
                          "\n"
                          "processor\t: 2\n"
                          "physical id\t: 1\n"
                          "core id\t\t: 0\n"
                          "\n"
                          "processor\t: 3\n"
                          "physical id\t: 1\n"
                          "core id\t\t: 0\n"),
        topology));
    CHECK(topology.logicalCores == 4);
    CHECK(topology.packages == 2);
    CHECK(topology.physicalCores == 3);
    CHECK(topology.cacheL3Bytes == 12288ULL * 1024);
    CHECK(topology.model == QByteArrayLiteral("Test CPU"));

    tmog::CpuTopology empty;
    CHECK(!tmog::parseCpuinfoTopology(QByteArrayLiteral("garbage\n"), empty));
}

void testStartupApproval()
{
    using tmog::StartupState;
    CHECK(tmog::startupApprovalState({}, false) == StartupState::Enabled);
    CHECK(tmog::startupApprovalState(QByteArray::fromHex("020000000000000000000000"), true)
          == StartupState::Disabled);
    CHECK(tmog::startupApprovalState(QByteArray::fromHex("000000000000000000000000"), true)
          == StartupState::Enabled);
    CHECK(tmog::startupApprovalState(QByteArray::fromHex("030000000000000000000000"), true)
          == StartupState::Enabled);
    CHECK(tmog::startupApprovalState(QByteArray::fromHex("010000000000000000000000"), true)
          == StartupState::Enabled);
    CHECK(tmog::startupApprovalState(QByteArray::fromHex("ff"), true) == StartupState::Unknown);
    CHECK(tmog::startupApprovalState({}, true) == StartupState::Unknown);
    const QByteArray blob = tmog::startupApprovalBlob(true);
    CHECK(blob.size() == 12 && blob.startsWith("\x02"));
    CHECK(tmog::startupApprovalState(blob, true) == StartupState::Disabled);
}

void testStartupWow32()
{
#ifdef Q_OS_WIN
    const QString name =
        QStringLiteral("TMOG_TEST32_%1").arg(QCoreApplication::applicationPid());
    struct Cleanup
    {
        QString valueName;
        ~Cleanup()
        {
            const REGSAM views[] = {static_cast<REGSAM>(0), KEY_WOW64_32KEY};
            for (REGSAM view : views) {
                HKEY run = nullptr;
                if (RegOpenKeyExW(HKEY_CURRENT_USER,
                                  L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                                  0,
                                  KEY_SET_VALUE | view,
                                  &run)
                    == ERROR_SUCCESS) {
                    RegDeleteValueW(run, reinterpret_cast<LPCWSTR>(valueName.utf16()));
                    RegCloseKey(run);
                }
                HKEY approval = nullptr;
                if (RegOpenKeyExW(
                        HKEY_CURRENT_USER,
                        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run",
                        0,
                        KEY_SET_VALUE | view,
                        &approval)
                    == ERROR_SUCCESS) {
                    RegDeleteValueW(approval, reinterpret_cast<LPCWSTR>(valueName.utf16()));
                    RegCloseKey(approval);
                }
            }
        }
    } cleanup{name};
    HKEY run = nullptr;
    CHECK(RegCreateKeyExW(HKEY_CURRENT_USER,
                          L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                          0,
                          nullptr,
                          0,
                          KEY_SET_VALUE | KEY_WOW64_32KEY,
                          nullptr,
                          &run,
                          nullptr)
          == ERROR_SUCCESS);
    const QString target = QStringLiteral("C:\\Windows\\System32\\notepad.exe");
    CHECK(RegSetValueExW(run,
                         reinterpret_cast<LPCWSTR>(name.utf16()),
                         0,
                         REG_SZ,
                         reinterpret_cast<const BYTE *>(target.utf16()),
                         static_cast<DWORD>((target.size() + 1) * 2))
          == ERROR_SUCCESS);
    RegCloseKey(run);

    QTemporaryDir dir;
    CHECK(dir.isValid());
    tmog::MetricsSampler sampler(dir.filePath(QStringLiteral("apphistory.json")));
    // The HKCU 32-bit view may mirror the 64-bit one: accept either tag.
    QString foundId;
    for (const tmog::StartupEntry &entry : sampler.sample().startupEntries) {
        if (entry.name == name) {
            foundId = entry.id;
            CHECK(entry.state == tmog::StartupState::Enabled);
        }
    }
    CHECK(!foundId.isEmpty());
    CHECK(tmog::setStartupEnabled(foundId, false).ok);
    const REGSAM view = foundId.contains(QStringLiteral("HKCU32")) ? KEY_WOW64_32KEY : 0;
    HKEY approval = nullptr;
    CHECK(RegOpenKeyExW(HKEY_CURRENT_USER,
                        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run",
                        0,
                        KEY_QUERY_VALUE | view,
                        &approval)
          == ERROR_SUCCESS);
    BYTE blob[64]{};
    DWORD blobSize = sizeof(blob);
    CHECK(RegQueryValueExW(approval,
                           reinterpret_cast<LPCWSTR>(name.utf16()),
                           nullptr,
                           nullptr,
                           blob,
                           &blobSize)
          == ERROR_SUCCESS);
    RegCloseKey(approval);
    CHECK(blobSize >= 1 && blob[0] == 0x02);
    CHECK(tmog::setStartupEnabled(foundId, true).ok);
#endif
}

void testStartupRoundTrip()
{
#ifdef Q_OS_WIN
    const QString name =
        QStringLiteral("TMOG_TEST_%1").arg(QCoreApplication::applicationPid());
    struct Cleanup
    {
        QString valueName;
        ~Cleanup()
        {
            HKEY run = nullptr;
            if (RegOpenKeyExW(HKEY_CURRENT_USER,
                              L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                              0,
                              KEY_SET_VALUE,
                              &run)
                == ERROR_SUCCESS) {
                RegDeleteValueW(run, reinterpret_cast<LPCWSTR>(valueName.utf16()));
                RegCloseKey(run);
            }
            HKEY approval = nullptr;
            if (RegOpenKeyExW(
                    HKEY_CURRENT_USER,
                    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run",
                    0,
                    KEY_SET_VALUE,
                    &approval)
                == ERROR_SUCCESS) {
                RegDeleteValueW(approval, reinterpret_cast<LPCWSTR>(valueName.utf16()));
                RegCloseKey(approval);
            }
        }
    } cleanup{name};
    HKEY run = nullptr;
    CHECK(RegCreateKeyExW(HKEY_CURRENT_USER,
                          L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                          0,
                          nullptr,
                          0,
                          KEY_SET_VALUE,
                          nullptr,
                          &run,
                          nullptr)
          == ERROR_SUCCESS);
    const QString target = QStringLiteral("C:\\Windows\\System32\\notepad.exe");
    CHECK(RegSetValueExW(run,
                         reinterpret_cast<LPCWSTR>(name.utf16()),
                         0,
                         REG_SZ,
                         reinterpret_cast<const BYTE *>(target.utf16()),
                         static_cast<DWORD>((target.size() + 1) * 2))
          == ERROR_SUCCESS);
    RegCloseKey(run);

    const QString id = QStringLiteral("win-run:HKCU:") + name;
    QTemporaryDir winHistoryDir;
    CHECK(winHistoryDir.isValid());
    tmog::MetricsSampler sampler(
        winHistoryDir.filePath(QStringLiteral("apphistory.json")));
    bool found = false;
    for (const tmog::StartupEntry &entry : sampler.sample().startupEntries) {
        CHECK(!entry.id.isEmpty() && !entry.name.isEmpty());
        if (entry.id == id) {
            found = true;
            CHECK(entry.state == tmog::StartupState::Enabled);
        }
    }
    CHECK(found);
    CHECK(tmog::setStartupEnabled(id, false).ok);
    HKEY approval = nullptr;
    CHECK(RegOpenKeyExW(HKEY_CURRENT_USER,
                        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run",
                        0,
                        KEY_QUERY_VALUE,
                        &approval)
          == ERROR_SUCCESS);
    BYTE blob[64]{};
    DWORD blobSize = sizeof(blob);
    CHECK(RegQueryValueExW(approval,
                           reinterpret_cast<LPCWSTR>(name.utf16()),
                           nullptr,
                           nullptr,
                           blob,
                           &blobSize)
          == ERROR_SUCCESS);
    RegCloseKey(approval);
    CHECK(blobSize >= 1 && blob[0] == 0x02);
    CHECK(tmog::setStartupEnabled(id, true).ok);
    bool approvalGone = false;
    HKEY approvalCheck = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run",
                      0,
                      KEY_QUERY_VALUE,
                      &approvalCheck)
        != ERROR_SUCCESS) {
        approvalGone = true;
    } else {
        approvalGone = RegQueryValueExW(approvalCheck,
                                        reinterpret_cast<LPCWSTR>(name.utf16()),
                                        nullptr,
                                        nullptr,
                                        nullptr,
                                        nullptr)
            == ERROR_FILE_NOT_FOUND;
        RegCloseKey(approvalCheck);
    }
    CHECK(approvalGone);
#elif defined(Q_OS_MACOS)
    const QString dir = QDir::homePath() + QStringLiteral("/Library/LaunchAgents");
    QDir().mkpath(dir);
    const QString label =
        QStringLiteral("tmog.test.%1").arg(QCoreApplication::applicationPid());
    const QString file = dir + QLatin1Char('/') + label + QStringLiteral(".plist");
    struct FileCleanup
    {
        QString path;
        ~FileCleanup()
        {
            QFile::remove(path);
        }
    } fileCleanup{file};
    QFile plist(file);
    CHECK(plist.open(QIODevice::WriteOnly | QIODevice::Text));
    plist.write("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
                "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
                "<plist version=\"1.0\"><dict>\n"
                "<key>Label</key><string>");
    plist.write(label.toUtf8());
    plist.write("</string>\n<key>Program</key><string>/usr/bin/true</string>\n"
                "<key>RunAtLoad</key><true/>\n</dict></plist>\n");
    plist.close();

    const QString id = QStringLiteral("launchd:user:") + label;
    QTemporaryDir launchdHistoryDir;
    CHECK(launchdHistoryDir.isValid());
    tmog::MetricsSampler sampler(
        launchdHistoryDir.filePath(QStringLiteral("apphistory.json")));
    bool found = false;
    for (const tmog::StartupEntry &entry : sampler.sample().startupEntries) {
        CHECK(!entry.id.isEmpty() && !entry.name.isEmpty());
        if (entry.id == id) {
            found = true;
            CHECK(entry.state == tmog::StartupState::Enabled);
        }
    }
    CHECK(found);
    CHECK(tmog::setStartupEnabled(id, false).ok);
    QFile checkDisabled(file);
    CHECK(checkDisabled.open(QIODevice::ReadOnly));
    CHECK(checkDisabled.readAll().contains("Disabled"));
    CHECK(tmog::setStartupEnabled(id, true).ok);
    QFile checkEnabled(file);
    CHECK(checkEnabled.open(QIODevice::ReadOnly));
    CHECK(!checkEnabled.readAll().contains("Disabled"));
#else
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
        + QStringLiteral("/autostart");
    QDir().mkpath(dir);
    const QString file = dir
        + QStringLiteral("/tmog-test-%1.desktop").arg(QCoreApplication::applicationPid());
    struct FileCleanup
    {
        QString path;
        ~FileCleanup()
        {
            QFile::remove(path);
        }
    } fileCleanup{file};
    QFile desktop(file);
    CHECK(desktop.open(QIODevice::WriteOnly | QIODevice::Text));
    desktop.write("[Desktop Entry]\nType=Application\nName=TMOG Test\nExec=/bin/true\n");
    desktop.close();

    const QString id = QStringLiteral("xdg:") + file;
    QTemporaryDir xdgHistoryDir;
    CHECK(xdgHistoryDir.isValid());
    tmog::MetricsSampler sampler(
        xdgHistoryDir.filePath(QStringLiteral("apphistory.json")));
    bool found = false;
    for (const tmog::StartupEntry &entry : sampler.sample().startupEntries) {
        CHECK(!entry.id.isEmpty() && !entry.name.isEmpty());
        if (entry.id == id) {
            found = true;
            CHECK(entry.state == tmog::StartupState::Enabled);
        }
    }
    CHECK(found);
    CHECK(tmog::setStartupEnabled(id, false).ok);
    QFile checkDisabled(file);
    CHECK(checkDisabled.open(QIODevice::ReadOnly));
    CHECK(checkDisabled.readAll().contains("Hidden=true"));
    CHECK(tmog::setStartupEnabled(id, true).ok);
    QFile checkEnabled(file);
    CHECK(checkEnabled.open(QIODevice::ReadOnly));
    CHECK(!checkEnabled.readAll().contains("Hidden=true"));
#endif
}

void testNetParsers()
{
    CHECK(tmog::formatIpv4Address(0x7F000001u) == QStringLiteral("127.0.0.1"));
    CHECK(tmog::formatIpv4Address(0xC0A83C0Bu) == QStringLiteral("192.168.60.11"));
    CHECK(tmog::formatIpv4AddressFromWire(0x0100007Fu) == QStringLiteral("127.0.0.1"));
    CHECK(tmog::formatIpv4AddressFromWire(0x1B01A8C0u) == QStringLiteral("192.168.1.27"));
    CHECK(tmog::formatIpv4AddressFromWire(0x00000000u) == QStringLiteral("0.0.0.0"));
    CHECK(tmog::formatIpv6Address(QByteArray::fromHex("00000000000000000000000000000001"))
          == QStringLiteral("0:0:0:0:0:0:0:1"));
    CHECK(tmog::formatIpv6Address(QByteArray::fromHex("fe800000000000000000000000000001"))
          == QStringLiteral("fe80:0:0:0:0:0:0:1"));
    CHECK(tmog::formatIpv6Address(QByteArrayLiteral("short")) == QStringLiteral("—"));
    CHECK(tmog::macTcpStateName(4) == QStringLiteral("ESTABLISHED"));
    CHECK(tmog::macTcpStateName(1) == QStringLiteral("LISTEN"));
    CHECK(tmog::macTcpStateName(99) == QStringLiteral("UNKNOWN"));

    QVector<tmog::ProcNetConnection> rows;
    tmog::parseProcNet(
        QByteArrayLiteral(
            "  sl  local_address rem_address   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode\n"
            "   0: 0100007F:1F90 0B3CA8C0:01BB 01 00000000:00000000 00:00000000 00000000  1000        0 54321 1 0000000000000000 20 0 0 10 0\n"
            "   1: 00000000:0016 00000000:0000 0A 00000000:00000000 00:00000000 00000000     0        0 12345 1 0000000000000000 20 0 0 10 -1\n"),
        QStringLiteral("TCP"),
        rows);
    CHECK(rows.size() == 2);
    CHECK(rows.at(0).localAddress == QStringLiteral("127.0.0.1"));
    CHECK(rows.at(0).localPort == 8080);
    CHECK(rows.at(0).remoteAddress == QStringLiteral("192.168.60.11"));
    CHECK(rows.at(0).remotePort == 443);
    CHECK(rows.at(0).state == QStringLiteral("ESTABLISHED"));
    CHECK(rows.at(0).inode == 54321);
    CHECK(rows.at(1).localAddress == QStringLiteral("0.0.0.0"));
    CHECK(rows.at(1).localPort == 22);
    CHECK(rows.at(1).remoteAddress.isEmpty());
    CHECK(rows.at(1).state == QStringLiteral("LISTEN"));

    QVector<tmog::ProcNetConnection> v6;
    tmog::parseProcNet(
        QByteArrayLiteral(
            "  sl  local_address rem_address   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode\n"
            "   0: 00000000000000000000000001000000:1F90 00000000000000000000000000000000:0000 0A 00000000:00000000 00:00000000 00000000     0        0 999 1 0000000000000000 20 0 0 10 -1\n"),
        QStringLiteral("TCP"),
        v6);
    CHECK(v6.size() == 1);
    CHECK(v6.at(0).localAddress == QStringLiteral("0:0:0:0:0:0:0:1"));
    CHECK(v6.at(0).localPort == 8080);

    QVector<tmog::ProcNetConnection> udp;
    tmog::parseProcNet(
        QByteArrayLiteral(
            "  sl  local_address rem_address   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode\n"
            "   7: 00000000:0035 00000000:0000 07 00000000:00000000 00:00000000 00000000     0        0 777 1 0000000000000000 20 0 0 10 -1\n"),
        QStringLiteral("UDP"),
        udp);
    CHECK(udp.size() == 1);
    CHECK(udp.at(0).state.isEmpty());
    CHECK(udp.at(0).inode == 777);
}

void testBenchmarks()
{
    CHECK(tmog::formatBenchmarkScore(1500000000.0, QStringLiteral("ops/s"))
          == QStringLiteral("1.50 Gops/s"));
    CHECK(tmog::formatBenchmarkScore(512.0, QStringLiteral("ops/s"))
          == QStringLiteral("512 ops/s"));
    CHECK(tmog::formatBenchmarkScore(45.678, QStringLiteral("frames/s"))
          == QStringLiteral("45.7 frames/s"));
    CHECK(!tmog::benchmarkMethodology().isEmpty());
    CHECK(tmog::benchmarkMethodology().contains(QStringLiteral("local")));

    std::atomic<bool> cancel{false};
    int callbacks = 0;
    const QVector<tmog::BenchmarkResult> results = tmog::runBenchmarkSuite(
        tmog::smokeBenchmarkParams(), cancel,
        [&](const tmog::BenchmarkResult &) { ++callbacks; });
    CHECK(results.size() == 6);
    CHECK(callbacks == 6);
    for (const tmog::BenchmarkResult &result : results) {
        if (result.id == QStringLiteral("gpu")) {
            // Headless test hosts have no GL; the honest unavailable path
            // is the assertion there.
            CHECK(result.completed ? result.value > 0.0 : !result.detail.isEmpty());
        } else {
            CHECK(result.completed);
            CHECK(result.value > 0.0);
            CHECK(!result.detail.isEmpty());
        }
        CHECK(result.durationMs >= 0);
    }

    std::atomic<bool> preCancelled{true};
    CHECK(tmog::runBenchmarkSuite(tmog::smokeBenchmarkParams(), preCancelled)
              .isEmpty());

    std::atomic<bool> midCancel{false};
    const QVector<tmog::BenchmarkResult> partial = tmog::runBenchmarkSuite(
        tmog::smokeBenchmarkParams(), midCancel,
        [&](const tmog::BenchmarkResult &) { midCancel.store(true); });
    CHECK(partial.size() == 1);

    QTemporaryDir dir;
    CHECK(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("benchmarks.json"));
    tmog::BenchmarkRun run;
    run.startedIso = QStringLiteral("2026-01-01T00:00:00Z");
    run.cpuModel = QStringLiteral("Test CPU");
    run.logicalCpus = 8;
    run.results = results;
    CHECK(tmog::saveBenchmarkHistory(path, {run}));
    const QVector<tmog::BenchmarkRun> loaded = tmog::loadBenchmarkHistory(path);
    CHECK(loaded.size() == 1);
    CHECK(loaded.at(0).startedIso == run.startedIso);
    CHECK(loaded.at(0).cpuModel == run.cpuModel);
    CHECK(loaded.at(0).logicalCpus == 8);
    CHECK(loaded.at(0).results.size() == results.size());
    CHECK(loaded.at(0).results.at(0).detail == results.at(0).detail);

    QFile bad(dir.filePath(QStringLiteral("bad.json")));
    CHECK(bad.open(QIODevice::WriteOnly));
    CHECK(bad.write("{nope") > 0);
    bad.close();
    CHECK(tmog::loadBenchmarkHistory(dir.filePath(QStringLiteral("bad.json")))
              .isEmpty());
    CHECK(tmog::loadBenchmarkHistory(dir.filePath(QStringLiteral("missing.json")))
              .isEmpty());
}

void testInstalledApps()
{
    CHECK(tmog::formatInstallDate(QStringLiteral("20240115"))
          == QStringLiteral("2024-01-15"));
    CHECK(tmog::formatInstallDate(QString()).isEmpty());
    CHECK(tmog::formatInstallDate(QStringLiteral("2024-01-15"))
          == QStringLiteral("2024-01-15"));
    CHECK(tmog::formatInstallDate(QStringLiteral("bogus")) == QStringLiteral("bogus"));

    QVector<tmog::InstalledApp> dpkg;
    tmog::parseDpkgQuery(
        QByteArrayLiteral("bash\t5.1-6ubuntu1\t1868\tUbuntu Developers <ubuntu-devel-discuss@lists.ubuntu.com>\n"
                          "broken-line\n"
                          "noversion\t\t100\tNobody\n"),
        dpkg);
    CHECK(dpkg.size() == 2);
    CHECK(dpkg.at(0).name == QStringLiteral("bash"));
    CHECK(dpkg.at(0).version == QStringLiteral("5.1-6ubuntu1"));
    CHECK(dpkg.at(0).sizeBytes == 1868ULL * 1024ULL);
    CHECK(dpkg.at(0).sizeKnown);
    CHECK(dpkg.at(0).publisher == QStringLiteral("Ubuntu Developers"));
    CHECK(dpkg.at(0).location == QStringLiteral("dpkg"));
    CHECK(dpkg.at(0).uninstallToken == QStringLiteral("dpkg:bash"));
    CHECK(dpkg.at(0).canUninstall);
    CHECK(dpkg.at(1).version.isEmpty());

    QVector<tmog::InstalledApp> rpm;
    tmog::parseRpmQuery(QByteArrayLiteral("bash\t5.1-1.fc38\t1218976\tFedora Project\n"
                                         "kernel\t6.5-1\t0\t(none)\n"),
                       rpm);
    CHECK(rpm.size() == 2);
    CHECK(rpm.at(0).sizeBytes == 1218976ULL);
    CHECK(rpm.at(0).sizeKnown);
    CHECK(rpm.at(1).publisher.isEmpty());
    CHECK(rpm.at(1).uninstallToken == QStringLiteral("rpm:kernel"));

    const QHash<QString, quint64> sizes = tmog::parseDuSizes(
        QByteArrayLiteral("1024\t/Applications/Foo.app\n"
                          "2048\t/Applications/Bar Baz.app\n"
                          "bogus\n"));
    CHECK(sizes.size() == 2);
    CHECK(sizes.value(QStringLiteral("/Applications/Bar Baz.app")) == 2048ULL);
    tmog::MacBundle foo;
    foo.path = QStringLiteral("/Applications/Foo.app");
    foo.name = QStringLiteral("Foo");
    foo.version = QStringLiteral("1.2");
    tmog::MacBundle missing;
    missing.path = QStringLiteral("/Applications/Missing.app");
    missing.name = QStringLiteral("Missing");
    const QVector<tmog::InstalledApp> mac = tmog::joinMacApps({foo, missing}, sizes);
    CHECK(mac.size() == 2);
    CHECK(mac.at(0).sizeKnown);
    CHECK(mac.at(0).sizeBytes == 1024ULL * 1024ULL);
    CHECK(mac.at(0).uninstallToken == QStringLiteral("trash:/Applications/Foo.app"));
    CHECK(!mac.at(1).sizeKnown);
    CHECK(mac.at(1).sizeBytes == 0);
    CHECK(mac.at(1).version.isEmpty());

    tmog::auditClear();
    CHECK(tmog::auditSummary(4) == QStringLiteral("No actions yet this session"));
    tmog::auditRecord(QStringLiteral("app.uninstall"),
                      QStringLiteral("Foo"),
                      true,
                      QStringLiteral("Removed."));
    tmog::auditRecord(QStringLiteral("service.stop"),
                      QStringLiteral("bar"),
                      false,
                      QStringLiteral("Denied."));
    const QString summary = tmog::auditSummary(4);
    CHECK(summary.contains(QStringLiteral("app.uninstall Foo — Removed.")));
    CHECK(summary.contains(QStringLiteral("FAILED: Denied.")));
    CHECK(summary.indexOf(QStringLiteral("service.stop"))
          < summary.indexOf(QStringLiteral("app.uninstall")));
    CHECK(tmog::auditSummary(1).contains(QStringLiteral("service.stop")));
    CHECK(!tmog::auditSummary(1).contains(QStringLiteral("app.uninstall")));
    tmog::auditClear();

    QTemporaryDir dir;
    CHECK(dir.isValid());
    tmog::MetricsSampler sampler(dir.filePath(QStringLiteral("apphistory.json")));
    const tmog::MetricsSnapshot snap = sampler.sample();
    CHECK(!snap.apps.isEmpty());
    if (snap.apps.isEmpty()) {
        CHECK(!snap.appsError.isEmpty());
    }
    for (const tmog::InstalledApp &app : snap.apps) {
        CHECK(!app.name.isEmpty());
        if (!app.canUninstall) {
            CHECK(app.uninstallToken.isEmpty());
        }
    }
    sampler.resetAppsCache();
    CHECK(!sampler.sample().apps.isEmpty());
}

void testAppActions()
{
    tmog::auditClear();
    const tmog::ActionResult bogus =
        tmog::uninstallApp(QStringLiteral("Nope"), QStringLiteral("bogus-token"));
    CHECK(!bogus.ok);
    CHECK(!bogus.message.isEmpty());
    const tmog::ActionResult empty =
        tmog::uninstallApp(QString(), QString());
    CHECK(!empty.ok);
#if defined(Q_OS_WIN)
    const tmog::ActionResult missing = tmog::uninstallApp(
        QStringLiteral("Nope"), QStringLiteral("win:tmog-nonexistent-uninstaller-xyz.exe"));
    CHECK(!missing.ok);
    CHECK(!missing.message.isEmpty());
#elif defined(Q_OS_MACOS)
    const tmog::ActionResult gone = tmog::uninstallApp(
        QStringLiteral("Nope"),
        QStringLiteral("trash:/tmp/tmog-nonexistent-dir-xyz/definitely-not-here.app"));
    CHECK(!gone.ok);
    CHECK(!gone.message.isEmpty());
#else
    const tmog::ActionResult noPackage =
        tmog::uninstallApp(QStringLiteral("Nope"), QStringLiteral("dpkg:tmog-nonexistent-pkg"));
    CHECK(!noPackage.ok);
    CHECK(!noPackage.message.isEmpty());
    const tmog::ActionResult evil = tmog::uninstallApp(QStringLiteral("Nope"),
                                                       QStringLiteral("dpkg:../evil"));
    CHECK(!evil.ok);
    CHECK(!evil.message.isEmpty());
#endif
    const QVector<tmog::AuditEntry> logged = tmog::auditEntries();
    CHECK(!logged.isEmpty());
    CHECK(logged.last().action == QStringLiteral("app.uninstall"));
    tmog::auditClear();
}

void testServices()
{
    CHECK(tmog::winServiceStateName(4) == QStringLiteral("Running"));
    CHECK(tmog::winServiceStateName(1) == QStringLiteral("Stopped"));
    CHECK(tmog::winServiceStateName(2) == QStringLiteral("Starting"));
    CHECK(tmog::winServiceStateName(99) == QStringLiteral("Unknown"));
    CHECK(tmog::winServiceStartupName(2, false) == QStringLiteral("Automatic"));
    CHECK(tmog::winServiceStartupName(2, true) == QStringLiteral("Automatic (Delayed)"));
    CHECK(tmog::winServiceStartupName(3, false) == QStringLiteral("Manual"));
    CHECK(tmog::winServiceStartupName(4, false) == QStringLiteral("Disabled"));
    CHECK(tmog::winServiceStartupName(9, false) == QStringLiteral("Unknown"));

    QVector<tmog::SystemdUnit> units;
    tmog::parseSystemctlUnits(
        QByteArrayLiteral("cron.service loaded active running Regular background program processing daemon\n"
                          "dbus.service loaded active running D-Bus System Message Bus\n"
                          "broken\n"),
        units);
    CHECK(units.size() == 2);
    CHECK(units.at(0).name == QStringLiteral("cron.service"));
    CHECK(units.at(0).active == QStringLiteral("active"));
    CHECK(units.at(0).sub == QStringLiteral("running"));
    CHECK(units.at(0).description
          == QStringLiteral("Regular background program processing daemon"));
    QVector<tmog::SystemdUnitFile> files;
    tmog::parseSystemctlUnitFiles(QByteArrayLiteral("cron.service enabled -\n"
                                                   "dbus.service static -\n"
                                                   "orphan.service disabled -\n"),
                                 files);
    CHECK(files.size() == 3);
    CHECK(tmog::systemdStartupName(QStringLiteral("enabled")) == QStringLiteral("Enabled"));
    CHECK(tmog::systemdStartupName(QStringLiteral("masked-runtime"))
          == QStringLiteral("Masked (runtime)"));
    CHECK(tmog::systemdStartupName(QStringLiteral("weird")) == QStringLiteral("Weird"));
    const QVector<tmog::ServiceInfo> joined = tmog::joinSystemdServices(units, files);
    CHECK(joined.size() == 3);
    CHECK(joined.at(0).startup == QStringLiteral("Enabled"));
    CHECK(joined.at(0).state == QStringLiteral("Active"));
    CHECK(joined.at(0).detail == QStringLiteral("running"));
    CHECK(joined.at(0).running);
    CHECK(!joined.at(0).transitional);
    CHECK(joined.at(1).startup == QStringLiteral("Static"));
    CHECK(joined.at(2).name == QStringLiteral("orphan.service"));
    CHECK(joined.at(2).state == QStringLiteral("Inactive"));
    CHECK(joined.at(2).startup == QStringLiteral("Disabled"));
    CHECK(!joined.at(2).running);

    QVector<tmog::LaunchdJob> jobs;
    tmog::parseLaunchctlList(QByteArrayLiteral("PID\tStatus\tLabel\n"
                                              "123\t0\tcom.example.running\n"
                                              "-\t0\tcom.example.loaded\n"
                                              "-\t78\tcom.example.failed\n"
                                              "bogus\n"),
                            jobs);
    CHECK(jobs.size() == 3);
    CHECK(jobs.at(0).label == QStringLiteral("com.example.running"));
    CHECK(jobs.at(0).pid == 123);
    CHECK(jobs.at(1).pid == -1);
    CHECK(jobs.at(2).status == 78);
    const QHash<QString, bool> disabled = tmog::parsePrintDisabled(
        QByteArrayLiteral("disabled services = {\n"
                          "\"com.example.loaded\" => true\n"
                          "\"com.example.running\" => false\n"
                          "}\n"));
    CHECK(disabled.value(QStringLiteral("com.example.loaded"), false));
    CHECK(!disabled.value(QStringLiteral("com.example.running"), true));
    tmog::LaunchdPlist autoPlist;
    autoPlist.label = QStringLiteral("com.example.running");
    autoPlist.path = QStringLiteral("/x.plist");
    autoPlist.runAtLoad = true;
    tmog::LaunchdPlist demandPlist;
    demandPlist.label = QStringLiteral("com.example.plistonly");
    demandPlist.path = QStringLiteral("/y.plist");
    const QVector<tmog::ServiceInfo> launchd = tmog::joinLaunchdServices(
        jobs, disabled, {autoPlist, demandPlist});
    CHECK(launchd.size() == 4);
    const auto findService = [](const QVector<tmog::ServiceInfo> &list,
                                const QString &label) {
        for (const tmog::ServiceInfo &info : list) {
            if (info.name == label) {
                return &info;
            }
        }
        return static_cast<const tmog::ServiceInfo *>(nullptr);
    };
    const tmog::ServiceInfo *running = findService(launchd, QStringLiteral("com.example.running"));
    CHECK(running != nullptr);
    CHECK(running->state == QStringLiteral("Running"));
    CHECK(running->running);
    CHECK(running->startup == QStringLiteral("Automatic"));
    CHECK(running->detail == QStringLiteral("/x.plist"));
    const tmog::ServiceInfo *loaded = findService(launchd, QStringLiteral("com.example.loaded"));
    CHECK(loaded != nullptr);
    CHECK(loaded->state == QStringLiteral("Loaded"));
    CHECK(loaded->startup == QStringLiteral("Disabled"));
    const tmog::ServiceInfo *failed = findService(launchd, QStringLiteral("com.example.failed"));
    CHECK(failed != nullptr);
    CHECK(failed->state == QStringLiteral("Loaded"));
    CHECK(failed->startup == QStringLiteral("On demand"));
    CHECK(failed->detail.isEmpty());
    const tmog::ServiceInfo *plistOnly =
        findService(launchd, QStringLiteral("com.example.plistonly"));
    CHECK(plistOnly != nullptr);
    CHECK(plistOnly->state == QStringLiteral("Not loaded"));
    CHECK(plistOnly->startup == QStringLiteral("On demand"));

    QTemporaryDir dir;
    CHECK(dir.isValid());
    tmog::MetricsSampler sampler(dir.filePath(QStringLiteral("apphistory.json")));
    const tmog::MetricsSnapshot snap = sampler.sample();
    CHECK(!snap.services.isEmpty());
    if (snap.services.isEmpty()) {
        CHECK(!snap.servicesError.isEmpty());
    }
    for (const tmog::ServiceInfo &service : snap.services) {
        CHECK(!service.name.isEmpty());
        CHECK(!service.state.isEmpty());
        CHECK(!service.startup.isEmpty());
    }
    sampler.resetServicesCache();
    CHECK(!sampler.sample().services.isEmpty());
}

void testServiceActions()
{
    tmog::auditClear();
    CHECK(tmog::auditEntries().isEmpty());
    tmog::auditRecord(QStringLiteral("service.start"),
                      QStringLiteral("cron"),
                      true,
                      QStringLiteral("Started."));
    tmog::auditRecord(QStringLiteral("service.stop"),
                      QStringLiteral("cron"),
                      false,
                      QStringLiteral("Denied."));
    QVector<tmog::AuditEntry> logged = tmog::auditEntries();
    CHECK(logged.size() == 2);
    CHECK(logged.at(0).action == QStringLiteral("service.start"));
    CHECK(logged.at(0).target == QStringLiteral("cron"));
    CHECK(logged.at(0).ok);
    CHECK(!logged.at(1).ok);
    CHECK(logged.at(0).wallMs > 0);
    for (int i = 0; i < tmog::maxAuditEntries() + 50; ++i) {
        tmog::auditRecord(QStringLiteral("x"), QString::number(i), true, QString());
    }
    CHECK(tmog::auditEntries().size() == tmog::maxAuditEntries());
    CHECK(tmog::auditEntries().first().target == QString::number(50));
    tmog::auditClear();

    const tmog::ActionResult startMissing = tmog::performServiceAction(
        QStringLiteral("tmog-nonexistent-xyz"), tmog::ServiceAction::Start);
    CHECK(!startMissing.ok);
    CHECK(!startMissing.message.isEmpty());
    const tmog::ActionResult stopMissing = tmog::performServiceAction(
        QStringLiteral("tmog-nonexistent-xyz"), tmog::ServiceAction::Stop);
    CHECK(!stopMissing.ok);
    CHECK(!stopMissing.message.isEmpty());
    const tmog::ActionResult restartMissing = tmog::performServiceAction(
        QStringLiteral("tmog-nonexistent-xyz"), tmog::ServiceAction::Restart);
    CHECK(!restartMissing.ok);
    CHECK(!restartMissing.message.isEmpty());
    const tmog::ActionResult emptyName =
        tmog::performServiceAction(QString(), tmog::ServiceAction::Start);
    CHECK(!emptyName.ok);
    const QVector<tmog::AuditEntry> attempts = tmog::auditEntries();
    CHECK(attempts.size() == 4);
    CHECK(attempts.at(0).action == QStringLiteral("service.start"));
    CHECK(attempts.at(0).target == QStringLiteral("tmog-nonexistent-xyz"));
    CHECK(!attempts.at(0).ok);

    const tmog::ServiceAccess missing =
        tmog::queryServiceAccess(QStringLiteral("tmog-nonexistent-xyz"));
#if defined(Q_OS_WIN)
    CHECK(!missing.canStart && !missing.canStop);
    CHECK(!missing.reason.isEmpty());
#elif defined(Q_OS_MACOS)
    // macOS can tell up front that no property list matches, so start is off.
    CHECK(!missing.canStart && missing.canStop);
    CHECK(!missing.reason.isEmpty());
#else
    CHECK(missing.canStart && missing.canStop);
#endif

    const tmog::ActionResult badPid =
        tmog::performProcessAction(0, 0, tmog::ProcessAction::End);
    CHECK(!badPid.ok);
    const tmog::ActionResult badStartup =
        tmog::setStartupEnabled(QStringLiteral("bogus:id"), true);
    CHECK(!badStartup.ok);
    const QVector<tmog::AuditEntry> all = tmog::auditEntries();
    CHECK(all.size() == 6);
    CHECK(all.at(4).action == QStringLiteral("process.end"));
    CHECK(all.at(5).action == QStringLiteral("startup.set"));
    tmog::auditClear();
}

void testUsers()
{
    QVector<tmog::PasswdUser> passwd;
    tmog::parsePasswdUsers(
        QByteArrayLiteral(
            "root:x:0:0:root:/root:/bin/bash\n"
            "donpely:x:1000:1000:Don Pely,Room 1:/home/donpely:/bin/bash\n"
            "nobody:x:65534:65534:nobody:/nonexistent:/usr/sbin/nologin\n"
            "# comment line\n"
            "broken-line\n"
            "badu:x:notanint:1::/bin/sh\n"),
        passwd);
    CHECK(passwd.size() == 3);
    CHECK(passwd.at(0).name == QStringLiteral("root"));
    CHECK(passwd.at(0).uid == 0);
    CHECK(passwd.at(0).shell == QStringLiteral("/bin/bash"));
    CHECK(passwd.at(1).name == QStringLiteral("donpely"));
    CHECK(passwd.at(1).uid == 1000);
    CHECK(passwd.at(1).gecos == QStringLiteral("Don Pely,Room 1"));
    CHECK(passwd.at(2).name == QStringLiteral("nobody"));

    CHECK(tmog::shellAllowsLogin(QStringLiteral("/bin/bash")));
    CHECK(tmog::shellAllowsLogin(QStringLiteral("zsh")));
    CHECK(!tmog::shellAllowsLogin(QStringLiteral("/usr/sbin/nologin")));
    CHECK(!tmog::shellAllowsLogin(QStringLiteral("/bin/false")));
    CHECK(!tmog::shellAllowsLogin(QString()));
    CHECK(!tmog::shellAllowsLogin(QStringLiteral("/bin/sync")));

    const tmog::UserInfo mapped = tmog::userInfoFromAccount(QStringLiteral("donpely"),
                                                            1000,
                                                            QStringLiteral("Don Pely,Room 1"),
                                                            QStringLiteral("/home/donpely"),
                                                            QStringLiteral("/bin/bash"));
    CHECK(mapped.fullName == QStringLiteral("Don Pely"));
    CHECK(mapped.idText == QStringLiteral("1000"));
    CHECK(mapped.idSort == 1000);
    CHECK(mapped.status == QStringLiteral("Login"));
    CHECK(mapped.statusRank == 1);
    CHECK(mapped.detail == QStringLiteral("/bin/bash · /home/donpely"));
    const tmog::UserInfo locked = tmog::userInfoFromAccount(QStringLiteral("nobody"),
                                                            65534,
                                                            QString(),
                                                            QStringLiteral("/nonexistent"),
                                                            QStringLiteral("/usr/sbin/nologin"));
    CHECK(locked.fullName.isEmpty());
    CHECK(locked.status == QStringLiteral("No login"));
    CHECK(locked.statusRank == 0);

    CHECK(tmog::sessionTypeForLine(QStringLiteral("console"), QString())
          == QStringLiteral("Console"));
    CHECK(tmog::sessionTypeForLine(QStringLiteral("tty1"), QString())
          == QStringLiteral("Console"));
    CHECK(tmog::sessionTypeForLine(QStringLiteral("pts/0"), QString())
          == QStringLiteral("Terminal"));
    CHECK(tmog::sessionTypeForLine(QStringLiteral("pts/1"), QStringLiteral("1.2.3.4"))
          == QStringLiteral("SSH"));
    CHECK(tmog::sessionTypeForLine(QStringLiteral("ttys000"), QString())
          == QStringLiteral("Terminal"));
    CHECK(tmog::sessionTypeForLine(QStringLiteral("ttys001"), QStringLiteral("host"))
          == QStringLiteral("SSH"));
    CHECK(tmog::sessionTypeForLine(QStringLiteral(":0"), QString())
          == QStringLiteral("Graphical"));
    CHECK(tmog::sessionTypeForLine(QStringLiteral("xyz"), QString())
          == QStringLiteral("Other"));
    CHECK(tmog::sessionTypeForLine(QStringLiteral("xyz"), QStringLiteral("h"))
          == QStringLiteral("Remote"));

    QTemporaryDir dir;
    CHECK(dir.isValid());
    tmog::MetricsSampler sampler(dir.filePath(QStringLiteral("apphistory.json")));
    const tmog::MetricsSnapshot snap = sampler.sample();
    CHECK(!snap.users.isEmpty());
    if (snap.users.isEmpty()) {
        CHECK(!snap.usersError.isEmpty());
    }
    for (const tmog::UserInfo &user : snap.users) {
        CHECK(!user.name.isEmpty());
        CHECK(!user.idText.isEmpty());
        CHECK(!user.status.isEmpty());
        CHECK(user.lastLogonWallMs >= 0);
    }
    for (const tmog::SessionInfo &session : snap.sessions) {
        CHECK(!session.user.isEmpty());
        CHECK(!session.sessionType.isEmpty());
        CHECK(!session.state.isEmpty());
        CHECK(session.loginWallMs >= 0);
    }
}

void testAppHistory()
{
    tmog::AppHistoryEntry avg;
    avg.cpuSeconds = 30.0;
    avg.runSeconds = 120.0;
    CHECK(tmog::appHistoryAvgCpu(avg) == 25.0);
    CHECK(tmog::appHistoryAvgCpu(tmog::AppHistoryEntry{}) == 0.0);

    QTemporaryDir dir;
    CHECK(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("apphistory.json"));
    tmog::AppHistoryTracker tracker(path);
    CHECK(tracker.entries().isEmpty());

    tmog::ProcessInfo first;
    first.pid = 1;
    first.name = QStringLiteral("Foo.exe");
    first.cpuPercent = 50.0;
    first.rssBytes = 1000;
    tracker.update({first}, 1000000);
    CHECK(tracker.entries().isEmpty());

    tmog::ProcessInfo second;
    second.pid = 2;
    second.name = QStringLiteral("FOO.EXE");
    second.cpuPercent = 25.0;
    second.rssBytes = 4000;
    tmog::ProcessInfo third;
    third.pid = 3;
    third.name = QStringLiteral("bar");
    third.rssBytes = 500;
    tracker.update({second, third}, 1010000);
    QVector<tmog::AppHistoryEntry> entries = tracker.entries();
    CHECK(entries.size() == 2);
    CHECK(entries.at(0).key == QStringLiteral("foo.exe"));
    CHECK(entries.at(0).displayName == QStringLiteral("FOO.EXE"));
    CHECK(entries.at(0).samples == 1);
    CHECK(entries.at(0).runSeconds == 10.0);
    CHECK(entries.at(0).cpuSeconds == 2.5);
    CHECK(entries.at(0).peakRssBytes == 4000);
    CHECK(entries.at(0).lastSeenMs == 1010000);
    CHECK(entries.at(1).key == QStringLiteral("bar"));
    CHECK(entries.at(1).samples == 1);
    CHECK(entries.at(1).runSeconds == 10.0);
    CHECK(entries.at(1).cpuSeconds == 0.0);
    CHECK(entries.at(1).peakRssBytes == 500);

    tracker.update({second}, 1015000);
    entries = tracker.entries();
    CHECK(entries.size() == 2);
    CHECK(entries.at(0).key == QStringLiteral("foo.exe"));
    CHECK(entries.at(0).samples == 2);
    CHECK(entries.at(0).runSeconds == 15.0);
    CHECK(entries.at(0).cpuSeconds == 3.75);
    CHECK(entries.at(1).key == QStringLiteral("bar"));
    CHECK(entries.at(1).samples == 1);

    CHECK(tracker.save());
    tmog::AppHistoryTracker reloaded(path);
    CHECK(reloaded.load());
    const QVector<tmog::AppHistoryEntry> back = reloaded.entries();
    CHECK(back.size() == 2);
    CHECK(back.at(0).key == QStringLiteral("foo.exe"));
    CHECK(back.at(0).samples == 2);
    CHECK(back.at(0).cpuSeconds == 3.75);
    CHECK(back.at(0).peakRssBytes == 4000);

    QFile bad(dir.filePath(QStringLiteral("bad.json")));
    CHECK(bad.open(QIODevice::WriteOnly));
    CHECK(bad.write("{nope") > 0);
    bad.close();
    tmog::AppHistoryTracker broken(dir.filePath(QStringLiteral("bad.json")));
    CHECK(!broken.load());
    CHECK(broken.entries().isEmpty());
    tmog::AppHistoryTracker missing(dir.filePath(QStringLiteral("missing.json")));
    CHECK(missing.load());
    CHECK(missing.entries().isEmpty());

    tmog::AppHistoryTracker multi(dir.filePath(QStringLiteral("multi.json")));
    tmog::ProcessInfo twinA;
    twinA.pid = 10;
    twinA.name = QStringLiteral("dup.exe");
    twinA.cpuPercent = 10.0;
    twinA.rssBytes = 100;
    multi.update({twinA}, 3000000);
    tmog::ProcessInfo twinB;
    twinB.pid = 11;
    twinB.name = QStringLiteral("dup.exe");
    twinB.cpuPercent = 30.0;
    twinB.rssBytes = 200;
    multi.update({twinA, twinB}, 3010000);
    const QVector<tmog::AppHistoryEntry> merged = multi.entries();
    CHECK(merged.size() == 1);
    CHECK(merged.at(0).samples == 1);
    CHECK(merged.at(0).runSeconds == 10.0);
    CHECK(merged.at(0).cpuSeconds == 4.0);
    CHECK(merged.at(0).peakRssBytes == 300);

    tracker.reset();
    CHECK(tracker.entries().isEmpty());

    tmog::AppHistoryTracker capped(dir.filePath(QStringLiteral("capped.json")));
    for (int i = 0; i <= tmog::maxAppHistoryApps() + 4; ++i) {
        tmog::ProcessInfo probe;
        probe.pid = static_cast<quint32>(100 + i);
        probe.name = QStringLiteral("app%1").arg(i);
        probe.rssBytes = 8;
        capped.update({probe}, 2000000 + i * 1000);
    }
    const QVector<tmog::AppHistoryEntry> kept = capped.entries();
    CHECK(kept.size() == tmog::maxAppHistoryApps());
    bool hasOld = false;
    bool hasNew = false;
    for (const tmog::AppHistoryEntry &entry : kept) {
        hasOld = hasOld || entry.key == QStringLiteral("app1");
        hasNew = hasNew || entry.key == QStringLiteral("app2004");
    }
    CHECK(!hasOld);
    CHECK(hasNew);

    tmog::MetricsSampler liveSampler(dir.filePath(QStringLiteral("live.json")));
    liveSampler.sample();
    QThread::msleep(300);
    const tmog::MetricsSnapshot live = liveSampler.sample();
    CHECK(!live.appHistory.isEmpty());
    for (const tmog::AppHistoryEntry &entry : live.appHistory) {
        CHECK(!entry.key.isEmpty());
        CHECK(entry.key == entry.displayName.toLower());
        CHECK(entry.samples >= 1);
        CHECK(entry.runSeconds > 0.0);
    }
    liveSampler.resetAppHistory();
    const tmog::MetricsSnapshot cleared = liveSampler.sample();
    QHash<QString, int> expected;
    for (const tmog::ProcessInfo &process : cleared.processes) {
        if (!process.name.isEmpty()) {
            expected[process.name.toLower()] += 1;
        }
    }
    CHECK(cleared.appHistory.size() == expected.size());
    for (const tmog::AppHistoryEntry &entry : cleared.appHistory) {
        CHECK(entry.samples == 1);
    }
}

void testDeepSpace()
{
    QTemporaryDir dir;
    CHECK(dir.isValid());
    QDir root(dir.path());
    CHECK(root.mkpath(QStringLiteral("big")));
    CHECK(root.mkpath(QStringLiteral("small/nested")));
    {
        QFile big(root.filePath(QStringLiteral("big/payload.bin")));
        CHECK(big.open(QIODevice::WriteOnly));
        big.write(QByteArray(64000, 'a'));
    }
    {
        QFile smallFile(root.filePath(QStringLiteral("small/nested/note.txt")));
        CHECK(smallFile.open(QIODevice::WriteOnly));
        smallFile.write(QByteArray(1000, 'b'));
    }

    const tmog::DeepSpaceResult result = tmog::scanDeepSpace(root.absolutePath());
    CHECK(result.error.isEmpty());
    CHECK(!result.cancelled);
    CHECK(result.fileCount == 2);
    CHECK(result.folderCount >= 3);
    CHECK(result.totalBytes == 65000);
    CHECK(!result.largest.isEmpty());
    CHECK(result.largest.first().path.endsWith(QStringLiteral("big")));
    CHECK(result.largest.first().bytes == 64000);

    // A cancelled scan keeps its partial totals and says it was stopped.
    std::atomic_bool cancel{true};
    const tmog::DeepSpaceResult stopped = tmog::scanDeepSpace(root.absolutePath(), &cancel);
    CHECK(stopped.cancelled);

    const tmog::DeepSpaceResult missing =
        tmog::scanDeepSpace(root.filePath(QStringLiteral("no-such-folder")));
    CHECK(!missing.error.isEmpty());
}

void testPnpHwids()
{
    CHECK(tmog::normalizeHwid(QStringLiteral(" pci\\ven_8086 "))
          == QStringLiteral("PCI\\VEN_8086"));
    CHECK(tmog::stripHwidRev(QStringLiteral("PCI\\VEN_8086&DEV_1234&REV_02"))
          == QStringLiteral("PCI\\VEN_8086&DEV_1234"));
    CHECK(tmog::stripHwidRev(QStringLiteral("PCI\\VEN_8086&DEV_1234"))
          == QStringLiteral("PCI\\VEN_8086&DEV_1234"));
    CHECK(tmog::isVirtualHwid(QStringLiteral("ROOT\\FOO")));
    CHECK(tmog::isVirtualHwid(QStringLiteral("SWD\\X")));
    CHECK(tmog::isVirtualHwid(QStringLiteral("STORAGE\\VOLUME\\X")));
    CHECK(!tmog::isVirtualHwid(QStringLiteral("PCI\\VEN_8086")));
    CHECK(!tmog::isVirtualHwid(QStringLiteral("HID\\VID_045E")));
    const QStringList ids = {QStringLiteral("SWD\\X"),
                             QStringLiteral("PCI\\VEN_8086&DEV_1234"),
                             QStringLiteral("USB\\VID_045E")};
    CHECK(tmog::firstRealHwid(ids) == QStringLiteral("PCI\\VEN_8086&DEV_1234"));
    CHECK(tmog::firstRealHwid(QStringList{QStringLiteral("SWD\\X")}).isEmpty());
    CHECK(tmog::pnpClassLabel(QStringLiteral("DISPLAY")) == QStringLiteral("Display"));
    CHECK(tmog::pnpClassLabel(QStringLiteral("net")) == QStringLiteral("Network"));
    CHECK(tmog::pnpClassLabel(QStringLiteral("SOFTWAREDEVICE"))
          == QStringLiteral("Software device"));
    CHECK(tmog::pnpClassLabel(QStringLiteral("WHATEVER")) == QStringLiteral("Whatever"));
    CHECK(tmog::pnpClassLabel(QString()).isEmpty());
    CHECK(tmog::windowsDriverDateToIso(QStringLiteral("6-21-2006"))
          == QStringLiteral("2006-06-21"));
    CHECK(tmog::windowsDriverDateToIso(QStringLiteral("not-a-date"))
          == QStringLiteral("not-a-date"));
    CHECK(tmog::oleAutomationDateToIso(25569.0) == QStringLiteral("1970-01-01"));
    CHECK(tmog::oleAutomationDateToIso(45000.0) == QStringLiteral("2023-03-15"));
    CHECK(tmog::oleAutomationDateToIso(0.0).isEmpty());
    // The Devices tab sorts ascending by Status, so these strings must
    // collate problems-first; renaming a status would silently break that.
    CHECK(QStringLiteral("Error") < QStringLiteral("OK"));
    CHECK(QStringLiteral("OK") < QStringLiteral("Unknown"));
}

void testWuMatch()
{
    tmog::PnpDeviceInfo gpu;
    gpu.instanceId = QStringLiteral("PCI\\VEN_10DE&DEV_1234&REV_A1\\1");
    gpu.name = QStringLiteral("Test GPU");
    gpu.date = QStringLiteral("2020-01-01");
    gpu.hardwareIds = QStringList{QStringLiteral("PCI\\VEN_10DE&DEV_1234&REV_A1")};

    tmog::PnpDeviceInfo mouse;
    mouse.name = QStringLiteral("Test mouse");
    mouse.date = QStringLiteral("2024-05-05");
    mouse.hardwareIds = QStringList{QStringLiteral("USB\\VID_045E&PID_1234")};

    tmog::PnpDeviceInfo bare;
    bare.name = QStringLiteral("No IDs");

    tmog::WuDriverOffer gpuOffer;
    gpuOffer.title = QStringLiteral("GPU driver");
    gpuOffer.date = QStringLiteral("2024-01-01");
    gpuOffer.hardwareIds = QStringList{QStringLiteral("pci\\ven_10de&dev_1234")};

    tmog::WuDriverOffer mouseOffer;
    mouseOffer.title = QStringLiteral("Mouse driver");
    mouseOffer.date = QStringLiteral("2020-01-01");
    mouseOffer.hardwareIds = QStringList{QStringLiteral("USB\\VID_045E&PID_1234")};

    tmog::WuDriverOffer orphan;
    orphan.title = QStringLiteral("Other hardware");
    orphan.hardwareIds = QStringList{QStringLiteral("PCI\\VEN_9999")};

    const QVector<tmog::PnpDeviceInfo> devices = {gpu, mouse, bare};
    const QVector<tmog::WuDriverOffer> offers = {gpuOffer, mouseOffer, orphan};
    const QVector<int> matched = tmog::matchWuOffers(devices, offers);
    CHECK(matched.size() == 3);
    CHECK(matched.at(0) == 0); // case- and revision-insensitive
    CHECK(matched.at(1) == 1);
    CHECK(matched.at(2) == -1); // no hardware IDs, no match
    CHECK(tmog::wuOfferState(gpu, gpuOffer) == QStringLiteral("Available"));
    CHECK(tmog::wuOfferState(mouse, mouseOffer) == QStringLiteral("Older build"));
    tmog::PnpDeviceInfo undated = gpu;
    undated.date.clear();
    CHECK(tmog::wuOfferState(undated, gpuOffer) == QStringLiteral("Available"));

#ifdef Q_OS_WIN
    QString error;
    const QVector<tmog::PnpDeviceInfo> live = tmog::enumeratePnpDevices(error);
    CHECK(error.isEmpty());
    CHECK(!live.isEmpty());
    // Empty names sort first and nameless nodes exist, so require a named
    // device somewhere instead of asserting on the first row.
    bool anyNamed = false;
    for (const tmog::PnpDeviceInfo &device : live) {
        if (!device.instanceId.isEmpty() && !device.name.isEmpty()) {
            anyNamed = true;
            break;
        }
    }
    CHECK(anyNamed);
#endif
}

void testInfBackup()
{
    CHECK(tmog::isSafeInfName(QStringLiteral("oem9.inf")));
    CHECK(tmog::isSafeInfName(QStringLiteral("OEM9.INF")));
    CHECK(!tmog::isSafeInfName(QString()));
    CHECK(!tmog::isSafeInfName(QStringLiteral("oem9")));
    CHECK(!tmog::isSafeInfName(QStringLiteral("../oem9.inf")));
    CHECK(!tmog::isSafeInfName(QStringLiteral("C:\\Windows\\INF\\oem9.inf")));
    CHECK(!tmog::isSafeInfName(QStringLiteral("sub/oem9.inf")));
    // Unsafe names fail before anything is created on disk.
    QString badError;
    const tmog::DriverBackupResult bad =
        tmog::backupDriverPackage(QStringLiteral("../x.inf"), QDir::tempPath(), badError);
    CHECK(!badError.isEmpty());
    CHECK(bad.path.isEmpty());
    CHECK(bad.fileCount == 0);

#ifdef Q_OS_WIN
    // Live: back up the first device that names an INF, into a temp dir that
    // cleans itself up.
    QString enumError;
    const QVector<tmog::PnpDeviceInfo> devices = tmog::enumeratePnpDevices(enumError);
    QString inf;
    for (const tmog::PnpDeviceInfo &device : devices) {
        if (!device.inf.isEmpty()) {
            inf = device.inf;
            break;
        }
    }
    if (!inf.isEmpty()) {
        QTemporaryDir dest;
        CHECK(dest.isValid());
        QString backupError;
        const tmog::DriverBackupResult result =
            tmog::backupDriverPackage(inf, dest.path(), backupError);
        CHECK(backupError.isEmpty());
        CHECK(result.fileCount > 0);
        CHECK(QDir(result.path).exists());
        CHECK(QFile::exists(QDir(result.path).filePath(inf)));
    }
#else
    QString platformError;
    tmog::backupDriverPackage(QStringLiteral("oem9.inf"), QDir::tempPath(), platformError);
    CHECK(!platformError.isEmpty());
#endif
}

void testDriverSignatures()
{
#ifdef Q_OS_WIN
    // Empty path yields an empty state, never a verdict.
    const tmog::DriverSignature empty = tmog::verifyDriverSignature(QString());
    CHECK(empty.state.isEmpty());

    // Random bytes in a temp file are definitely unsigned.
    QTemporaryDir dir;
    CHECK(dir.isValid());
    const QString junkPath = dir.filePath(QStringLiteral("unsigned.sys"));
    QFile junk(junkPath);
    CHECK(junk.open(QIODevice::WriteOnly));
    CHECK(junk.write(QByteArrayLiteral("not a driver, just bytes")) > 0);
    junk.close();
    const tmog::DriverSignature unsignedResult = tmog::verifyDriverSignature(junkPath);
    CHECK(unsignedResult.state == QStringLiteral("Unsigned"));

    // A Microsoft inbox driver is catalog-signed.
    const QString inbox = QString::fromLocal8Bit(qgetenv("SystemRoot"))
        + QStringLiteral("\\System32\\drivers\\ACPI.sys");
    CHECK(QFile::exists(inbox));
    const tmog::DriverSignature signedResult = tmog::verifyDriverSignature(inbox);
    CHECK(signedResult.state == QStringLiteral("Signed"));
    CHECK(signedResult.kind == QStringLiteral("catalog"));
#endif
}

void testDriverParsers()
{
    const QByteArray procModules =
        "nvidia 12345678 12 nvidia_modeset Live 0x0000000000000000\n"
        "snd_hda_intel 65536 3 - Live 0x0000000000000000\n"
        "truncated row\n";
    const QVector<tmog::ProcModuleRow> modules = tmog::parseProcModules(procModules);
    CHECK(modules.size() == 2);
    CHECK(modules.at(0).name == QStringLiteral("nvidia"));
    CHECK(modules.at(0).sizeBytes == 12345678ULL);
    CHECK(modules.at(0).refCount == 12);
    CHECK(modules.at(0).dependencies == QStringLiteral("nvidia_modeset"));
    CHECK(modules.at(0).state == QStringLiteral("Live"));
    CHECK(modules.at(1).dependencies == QStringLiteral("-"));

    const QByteArray kextTable =
        "Index Refs Address            Size       Wired      Name (Version) UUID <Linked Against>\n"
        "  12    2 0xfffffff00a000000 0x123000   0x123000   "
        "com.apple.driver.AppleSMC (1.2.3) "
        "ABCDEF01-2345-6789-ABCD-EF0123456789 <8 7>\n";
    const QVector<tmog::KextRow> kexts = tmog::parseKextTable(kextTable);
    CHECK(kexts.size() == 1);
    if (kexts.size() == 1) {
        CHECK(kexts.at(0).name == QStringLiteral("com.apple.driver.AppleSMC"));
        CHECK(kexts.at(0).version == QStringLiteral("1.2.3"));
        CHECK(kexts.at(0).refCount == 2);
        CHECK(kexts.at(0).sizeBytes == 0x123000ULL);
        CHECK(kexts.at(0).wired);
        CHECK(kexts.at(0).uuid == QStringLiteral("ABCDEF01-2345-6789-ABCD-EF0123456789"));
    }
}

void testFlightRecorder()
{
    tmog::MetricsSnapshot snapshot;
    snapshot.cpuPercent = tmog::Reading::available(37.5);
    snapshot.memoryPercent = tmog::Reading::available(61.0);
    snapshot.processPressure = tmog::Reading::available(0.4);
    snapshot.processCount = 210;
    snapshot.memoryUsedBytes = 8ULL * 1024 * 1024 * 1024;
    tmog::ProcessInfo busy;
    busy.pid = 42;
    busy.name = QStringLiteral("chrome");
    busy.cpuPercent = 12.5;
    busy.rssBytes = 512ULL * 1024 * 1024;
    tmog::ProcessInfo quiet;
    quiet.pid = 7;
    quiet.name = QStringLiteral("idle");
    quiet.cpuPercent = 0.0;
    snapshot.processes = {busy, quiet};

    tmog::FlightTrace trace =
        tmog::traceStart(QStringLiteral("TaskManagerOG by Don PELY"), QStringLiteral("test"), 1000);
    CHECK(tmog::traceAppend(trace, snapshot, 0));
    CHECK(tmog::traceAppend(trace, snapshot, 1000));
    CHECK(trace.samples.size() == 2);
    CHECK(trace.samples.at(0).headline == QStringLiteral("chrome"));
    CHECK(trace.samples.at(0).topProcesses.size() == 2);
    CHECK(tmog::traceDurationMs(trace) == 1000);
    CHECK(tmog::traceSummary(trace).contains(QStringLiteral("2 samples")));

    const QByteArray json = QJsonDocument(tmog::traceToJson(trace)).toJson();
    QString error = QStringLiteral("unset");
    const std::optional<tmog::FlightTrace> loaded = tmog::traceFromJson(json, &error);
    CHECK(loaded.has_value());
    CHECK(error.isEmpty());
    if (loaded) {
        CHECK(loaded->samples.size() == 2);
        CHECK(loaded->samples.at(0).cpu.value == 37.5);
        CHECK(loaded->samples.at(0).headline == QStringLiteral("chrome"));
        CHECK(loaded->samples.at(1).offsetMs == 1000);
        CHECK(loaded->samples.at(0).processCount == 210);
    }

    QString reason;
    CHECK(!tmog::traceFromJson("{\"schema\":\"other\",\"version\":1,\"samples\":[]}", &reason));
    CHECK(!reason.isEmpty());
    CHECK(!tmog::traceFromJson("{\"schema\":\"tmog-trace\",\"version\":2,\"samples\":[]}", &reason));
    CHECK(!tmog::traceFromJson("not json at all", &reason));
    CHECK(!tmog::traceFromJson(json, &reason, 16));

    QTemporaryDir dir;
    CHECK(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("trace.tmx"));
    CHECK(tmog::traceSave(path, trace, &reason));
    const std::optional<tmog::FlightTrace> reloaded = tmog::traceLoad(path, &reason);
    CHECK(reloaded.has_value());
    if (reloaded) {
        CHECK(reloaded->samples.size() == trace.samples.size());
        CHECK(reloaded->cadenceMs == trace.cadenceMs);
    }

    tmog::FlightTrace capped =
        tmog::traceStart(QStringLiteral("p"), QStringLiteral("t"), 1000);
    CHECK(tmog::traceAppend(capped, snapshot, 0, 1));
    CHECK(!tmog::traceAppend(capped, snapshot, 1000, 1));
}

void testTraceExport()
{
    tmog::FlightTrace trace;
    trace.product = QStringLiteral("TaskManagerOG by Don PELY");
    trace.platform = QStringLiteral("test");
    trace.startedIso = QStringLiteral("2026-01-01T00:00:00.000Z");
    trace.cadenceMs = 1000;

    tmog::TraceSample full;
    full.offsetMs = 0;
    full.cpu = tmog::Reading::available(37.5);
    full.memory = tmog::Reading::available(61.0);
    full.pressure = tmog::Reading::available(0.4);
    full.processCount = 210;
    full.memoryUsedBytes = 8ULL * 1024 * 1024 * 1024;
    full.headline = QStringLiteral("chrome");
    tmog::TraceProcess busy;
    busy.pid = 42;
    busy.name = QStringLiteral("chrome");
    busy.cpuPercent = 12.5;
    busy.rssBytes = 512ULL * 1024 * 1024;
    tmog::TraceProcess quiet;
    quiet.pid = 7;
    quiet.name = QStringLiteral("idle");
    quiet.cpuPercent = 0.0;
    quiet.rssBytes = 1024ULL * 1024;
    full.topProcesses = {busy, quiet};

    tmog::TraceSample gappy;
    gappy.offsetMs = 1000;
    gappy.cpu = tmog::Reading::denied(QStringLiteral("access denied"));
    gappy.memory = tmog::Reading::unavailable(QStringLiteral("no sensor"));
    gappy.pressure = tmog::Reading::pending(QStringLiteral("warming up"));

    tmog::TraceSample tricky;
    tricky.offsetMs = 2000;
    tricky.cpu = tmog::Reading::available(10.0);
    tricky.memory = tmog::Reading::available(20.0);
    tricky.pressure = tmog::Reading::available(1.25);
    tricky.processCount = 3;
    tricky.memoryUsedBytes = 512;
    tricky.headline = QStringLiteral("Pipe | \"Quoted\", name");
    tmog::TraceProcess odd;
    odd.pid = 9;
    odd.name = QStringLiteral("odd");
    odd.cpuPercent = 1.5;
    odd.rssBytes = 2048;
    tricky.topProcesses = {odd};

    trace.samples = {full, gappy, tricky};

    const QString expectedCsv =
        QStringLiteral("offset_ms,cpu_state,cpu_pct,mem_state,mem_pct,pressure_state,pressure,"
                       "processes,mem_used_bytes,headline,top1_pid,top1_cpu_pct,top1_rss_bytes\n"
                       "0,available,37.5,available,61.0,available,0.40,210,8589934592,chrome,42,"
                       "12.5,536870912\n"
                       "1000,denied,,unavailable,,pending,,0,0,,,,\n"
                       "2000,available,10.0,available,20.0,available,1.25,3,512,\"Pipe | "
                       "\"\"Quoted\"\", name\",9,1.5,2048\n");
    CHECK(tmog::traceToCsv(trace) == expectedCsv);

    const QString expectedMarkdown =
        QStringLiteral("# Flight Recorder trace\n"
                       "\n"
                       "- Product: TaskManagerOG by Don PELY\n"
                       "- Platform: test\n"
                       "- Started: 2026-01-01T00:00:00.000Z\n"
                       "- Cadence: 1000 ms\n"
                       "- 3 samples · 2 s · 1000 ms cadence\n"
                       "\n"
                       "## Samples\n"
                       "\n"
                       "| +ms | CPU | Mem | Pressure | Procs | Mem used | Busiest |\n"
                       "| --- | --- | --- | --- | --- | --- | --- |\n"
                       "| 0 | 37.5% | 61.0% | 0.40 | 210 | 8.0 GiB | chrome (pid 42, 12.5%) |\n"
                       "| 1000 | denied | unavailable | pending | 0 | 0 B | — |\n"
                       "| 2000 | 10.0% | 20.0% | 1.25 | 3 | 512 B | Pipe \\| \"Quoted\", name "
                       "(pid 9, 1.5%) |\n"
                       "\n"
                       "Full per-sample process lists and reading reasons stay in the .tmx "
                       "trace.\n");
    CHECK(tmog::traceToMarkdown(trace) == expectedMarkdown);

    const tmog::FlightTrace empty;
    CHECK(tmog::traceToCsv(empty)
          == QStringLiteral("offset_ms,cpu_state,cpu_pct,mem_state,mem_pct,pressure_state,"
                            "pressure,processes,mem_used_bytes,headline,top1_pid,top1_cpu_pct,"
                            "top1_rss_bytes\n"));
    CHECK(tmog::traceToMarkdown(empty).contains(QStringLiteral("No samples.")));

    QTemporaryDir dir;
    CHECK(dir.isValid());
    QString reason;
    const QString csvPath = dir.filePath(QStringLiteral("trace.csv"));
    const QString mdPath = dir.filePath(QStringLiteral("trace.md"));
    CHECK(tmog::traceExportCsv(csvPath, trace, &reason));
    CHECK(tmog::traceExportMarkdown(mdPath, trace, &reason));
    QFile csvFile(csvPath);
    CHECK(csvFile.open(QIODevice::ReadOnly));
    CHECK(QString::fromUtf8(csvFile.readAll()) == expectedCsv);
    QFile mdFile(mdPath);
    CHECK(mdFile.open(QIODevice::ReadOnly));
    CHECK(QString::fromUtf8(mdFile.readAll()) == expectedMarkdown);
}

void testLiveSampler()
{
    QTemporaryDir liveHistoryDir;
    CHECK(liveHistoryDir.isValid());
    tmog::MetricsSampler sampler(
        liveHistoryDir.filePath(QStringLiteral("apphistory.json")));
    const tmog::MetricsSnapshot first = sampler.sample();
    CHECK(first.cpuPercent.state == tmog::Availability::Pending);
    CHECK(first.networkDownPerSecond.state != tmog::Availability::Available);
    CHECK(first.memoryPercent.state == tmog::Availability::Available);
    CHECK(first.storagePercent.state == tmog::Availability::Available);
    CHECK(first.memoryTotalBytes > 0);
    CHECK(first.storageTotalBytes > 0);
    CHECK(!first.storageName.isEmpty());

    QThread::msleep(250);
    const tmog::MetricsSnapshot second = sampler.sample();
    CHECK(second.cpuPercent.state == tmog::Availability::Available);
    CHECK(second.memoryPercent.state == tmog::Availability::Available);
    CHECK(second.storagePercent.state == tmog::Availability::Available);
    CHECK(second.processPressure.state == tmog::Availability::Available);
    CHECK(second.processCount > 0);
    CHECK(second.logicalCpus > 0);
    CHECK(!second.systemInfo.osName.isEmpty());
    CHECK(second.systemInfo.cpu.logical > 0);
    CHECK(second.uptimeSeconds > 0);
    CHECK(second.bootWallMs > 0);
    CHECK(!second.processes.isEmpty());
    bool anyProcessCpu = false;
    for (const tmog::ProcessInfo &process : second.processes) {
        if (process.cpuPercent.has_value()) {
            anyProcessCpu = true;
            CHECK(process.cpuPercent.value() >= 0.0);
            CHECK(!process.name.isEmpty());
        }
    }
    CHECK(anyProcessCpu);
    CHECK(!second.connections.isEmpty());
    for (const tmog::ConnectionInfo &connection : second.connections) {
        CHECK(!connection.protocol.isEmpty());
        CHECK(!connection.localAddress.isEmpty());
    }
    CHECK(!second.processPressure.detail.isEmpty());
    if (second.processPressure.hasValue()) {
        CHECK(second.processPressure.value >= 0.0);
    }
    if (second.cpuPercent.hasValue()) {
        CHECK(second.cpuPercent.value >= 0.0 && second.cpuPercent.value <= 100.0);
    }
    if (second.memoryPercent.hasValue()) {
        CHECK(second.memoryPercent.value >= 0.0 && second.memoryPercent.value <= 100.0);
    }
    if (second.storagePercent.hasValue()) {
        CHECK(second.storagePercent.value >= 0.0 && second.storagePercent.value <= 100.0);
    }
    if (second.memoryTaxonomy.complete) {
        const tmog::MemoryTaxonomy &taxonomy = second.memoryTaxonomy;
        CHECK(taxonomy.totalBytes > 0);
        CHECK(taxonomy.wiredBytes + taxonomy.appBytes + taxonomy.compressedBytes
                  + taxonomy.cachedBytes + taxonomy.freeBytes
              == taxonomy.totalBytes);
        CHECK(taxonomy.freeBytes <= taxonomy.totalBytes);
    }

    const auto checkDetail = [](const tmog::Reading &reading) {
        CHECK(reading.hasValue() || !reading.detail.isEmpty());
    };
    checkDetail(second.cpuPercent);
    checkDetail(second.memoryPercent);
    checkDetail(second.storagePercent);
    checkDetail(second.networkDownPerSecond);
    checkDetail(second.networkUpPerSecond);
    checkDetail(second.processPressure);
    checkDetail(second.memoryPressureIndex);
    checkDetail(second.frequency.averageMHz);
    checkDetail(second.frequency.maxMHz);
    checkDetail(second.power.batteryPercent);
    checkDetail(second.power.batteryFlowW);

    sampler.reset();
    const tmog::MetricsSnapshot afterReset = sampler.sample();
    CHECK(afterReset.cpuPercent.state == tmog::Availability::Pending);
}

void testUpdaterCore()
{
    using namespace tmog;
    const QByteArray good =
        R"({"schema":1,"kind":"release-manifest","product":"TaskManagerOG by Don PELY",)"
        R"("version":"0.3.2","tag":"v0.3.2","channel":"prerelease",)"
        R"("published_at":"2026-12-12T19:00:00Z","notes":"x","assets":[)"
        R"({"name":"TaskManagerOG-0.3.2-windows-x64-portable.zip","size":10,)"
        R"("sha256":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",)"
        R"("url":"https://example.invalid/portable.zip"},)"
        R"({"name":"TaskManagerOG-0.3.2-windows-x64-setup.exe","size":20,)"
        R"("sha256":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",)"
        R"("url":"https://example.invalid/setup.exe"},)"
        R"({"name":"TaskManagerOG-0.3.2-macos-universal.dmg","size":30,)"
        R"("sha256":"CCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCC",)"
        R"("url":"https://example.invalid/app.dmg"}]})";
    const auto manifest = parseUpdateManifest(good);
    CHECK(manifest.has_value());
    if (manifest) {
        CHECK(manifest->version == QStringLiteral("0.3.2"));
        CHECK(manifest->tag == QStringLiteral("v0.3.2"));
        CHECK(manifest->assets.size() == 3);
        const auto win = chooseUpdateAsset(*manifest, QStringLiteral("windows"));
        CHECK(win.has_value());
        CHECK(win->name.endsWith(QStringLiteral("-windows-x64-setup.exe")));
        const auto mac = chooseUpdateAsset(*manifest, QStringLiteral("macos"));
        CHECK(mac.has_value() && mac->name.endsWith(QStringLiteral(".dmg")));
        CHECK(!chooseUpdateAsset(*manifest, QStringLiteral("linux")).has_value());
        CHECK(!chooseUpdateAsset(*manifest, QStringLiteral("solaris")).has_value());
    }

    CHECK(!parseUpdateManifest(QByteArrayLiteral("not json")).has_value());
    QByteArray badSchema = good;
    badSchema.replace(QByteArrayLiteral("\"schema\":1"), QByteArrayLiteral("\"schema\":2"));
    CHECK(!parseUpdateManifest(badSchema).has_value());
    QByteArray badProduct = good;
    badProduct.replace(QByteArrayLiteral("TaskManagerOG by Don PELY"),
                       QByteArrayLiteral("Other App"));
    CHECK(!parseUpdateManifest(badProduct).has_value());
    QByteArray badSha = good;
    badSha.replace(QByteArrayLiteral("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"),
                   QByteArrayLiteral("bbbb"));
    CHECK(!parseUpdateManifest(badSha).has_value());
    CHECK(!parseUpdateManifest(QByteArrayLiteral("{\"schema\":1}")).has_value());

    CHECK(compareVersions(QStringLiteral("0.3.2"), QStringLiteral("0.3.1")) > 0);
    CHECK(compareVersions(QStringLiteral("0.3.1"), QStringLiteral("0.3.2")) < 0);
    CHECK(compareVersions(QStringLiteral("0.10.0"), QStringLiteral("0.9.9")) > 0);
    CHECK(compareVersions(QStringLiteral("v1.0"), QStringLiteral("1.0.0")) == 0);
    CHECK(compareVersions(QStringLiteral("1.2"), QStringLiteral("1.2.0")) == 0);
    CHECK(compareVersions(QStringLiteral("1.2.1"), QStringLiteral("1.2")) > 0);
    CHECK(compareVersions(QStringLiteral("0.3.1"), QStringLiteral("0.3.1")) == 0);
    CHECK(!updatePlatformKey().isEmpty());
}

void testNavPitchFit()
{
    using namespace tmog::ui;
    const auto total = [](int available, int scale) {
        const int pitch = navDestinationPitch(available, 15, 5, scale);
        return 15 * pitch + 5 * navHeaderPitch(pitch, scale);
    };

    // Reference geometry (UI_SPEC): pitch 54 with 28px group headers.
    CHECK(navDestinationPitch(1400, 15, 5, 100) == 54);
    CHECK(navHeaderPitch(54, 100) == 28);
    CHECK(total(973, 100) <= 973);
    CHECK(navDestinationPitch(973, 15, 5, 100) == 54);

    // Regression: the fixed 54/28 scheme overflowed a 949px viewport by 1px,
    // which forced the rail scrollbar at the reference window size.
    CHECK(total(949, 100) <= 949);
    CHECK(navDestinationPitch(949, 15, 5, 100) >= 50);

    // Laptop (800px window) and minimum (760px window) heights must fit all
    // fifteen destinations plus five group headers without scrolling, while
    // rows stay tall enough for a 20px icon and 16px label.
    CHECK(total(593, 100) <= 593);
    CHECK(navDestinationPitch(593, 15, 5, 100) >= 28);
    CHECK(total(553, 100) <= 553);
    CHECK(navDestinationPitch(553, 15, 5, 100) >= 26);

    // Scaled text still fits at the reference height.
    CHECK(total(973, 150) <= 973);
    CHECK(total(973, 200) <= 973);

    // Degenerate inputs stay safe.
    CHECK(navDestinationPitch(0, 15, 5, 100) >= 24);
    CHECK(navDestinationPitch(500, 0, 0, 100) == 54);
}

void testSummaryBandFit()
{
    using namespace tmog::ui;
    const int weights[4] = {480, 260, 116, 116};
    const int minimums[4] = {192, 132, 100, 100};

    // Reference 1800x1156: content 1024px (1156 - 94 header - 38 status),
    // chrome 40px (10/10/10 spacings + 10 bottom margin) leaves 984px and the
    // bands keep their reference proportions (972px of weights + slack).
    int assigned[4] = {0, 0, 0, 0};
    assignBandHeights(984, minimums, weights, assigned);
    CHECK(assigned[0] + assigned[1] + assigned[2] + assigned[3] == 984);
    CHECK(assigned[0] >= 470 && assigned[0] <= 490);
    CHECK(assigned[1] >= 255 && assigned[1] <= 275);
    CHECK(assigned[2] >= 110 && assigned[2] <= 125);
    CHECK(assigned[3] >= 110 && assigned[3] <= 125);
    for (int i = 0; i < 4; ++i) {
        CHECK(assigned[i] >= minimums[i]);
    }

    // 1200x800 laptop window: content 668, budget 628. Whole page fits.
    assignBandHeights(628, minimums, weights, assigned);
    CHECK(assigned[0] + assigned[1] + assigned[2] + assigned[3] == 628);
    for (int i = 0; i < 4; ++i) {
        CHECK(assigned[i] >= minimums[i]);
    }

    // Minimum window 1200x760: content 628, budget 588, still fits.
    assignBandHeights(588, minimums, weights, assigned);
    CHECK(assigned[0] + assigned[1] + assigned[2] + assigned[3] == 588);
    for (int i = 0; i < 4; ++i) {
        CHECK(assigned[i] >= minimums[i]);
    }

    // Below the minimums sum the caller gets the minimums (scroll fallback
    // engages in the UI instead of clipping), never less.
    assignBandHeights(300, minimums, weights, assigned);
    for (int i = 0; i < 4; ++i) {
        CHECK(assigned[i] == minimums[i]);
    }
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    QTemporaryDir temporary;
    CHECK(temporary.isValid());
    if (temporary.isValid()) {
        testSettingsRoundTrip(temporary.path());
        testCorruptSettingsDoNotCrash(temporary.path());
    }

    testThemes();
    testIdentity();
    testReadingStates();
    testMetricsMath();
    testMemoryTaxonomy();
    testPressureIndex();
    testSmc();
    testGpuClock();
    testHistoryAppend();
    testLinuxMemDetail();
    testPressurePsi();
    testMemoryDetailLine();
    testTaxonomyFractions();
    testWindowsMemoryTaxonomy();
    testProcessTracker();
    testProcessActions();
    testCpuFreq();
    testCpuTopology();
    testStartupApproval();
    testStartupRoundTrip();
    testStartupWow32();
    testNetParsers();
    testDiskStats();
    testBenchmarks();
    testServices();
    testServiceActions();
    testInstalledApps();
    testAppActions();
    testUsers();
    testAppHistory();
    testProcParsers();
    testDeepSpace();
    testDriverParsers();
    testDriverSignatures();
    testPnpHwids();
    testWuMatch();
    testInfBackup();
    testFlightRecorder();
    testTraceExport();
    testNavPitchFit();
    testUpdaterCore();
    testSummaryBandFit();
    testLiveSampler();

    if (failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }

    std::printf("All checks passed\n");
    return 0;
}
