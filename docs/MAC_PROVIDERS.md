# macOS provider specification: memory, pressure, thermals, power, GPU

Concrete spec for the macOS measurement providers. Studied reference:
[Zesty0wl/mac-performance-monitor](https://github.com/Zesty0wl/mac-performance-monitor)
(MIT). Ideas and public-API choices only; no code is copied. Every formula below
is re-implemented in our own C++ with our own fixture tests.

Ground rules (shared with the reference author's discipline):

- Unknown, never zero. A missing sensor is `Unavailable`/`Denied` with a reason.
- Forecasts and estimates are never stored as recorded data.
- Discovery is pattern-based (prefix + sanity filter), never hardcoded per-chip
  tables; key names drift between M1/M2/M3/M4 generations.
- No root, no privileged helper for anything in this document. Everything here
  reads unprivileged. SMC *writes* (fan control) and `powermetrics` are
  explicitly out of scope.
- Every derived number carries its formula in a code comment plus a unit test.

## 1. Memory taxonomy (public APIs only)

Sources: `host_statistics64` (`vm_statistics64`), `sysctl hw.memsize`,
`sysctl vm.swapusage`, `host_page_size` (16 KiB Apple Silicon, 4 KiB Intel).

Buckets (all in bytes = pages x page size):

```
wired      = wire_count * pageSize
compressed = compressor_page_count * pageSize
appMemory  = max(internal_page_count - purgeable_count, 0) * pageSize
cached     = (external_page_count + purgeable_count) * pageSize
swapUsed   = vm.swapusage.xsu_used            // lives on disk, own trend
measured   = wired + appMemory + compressed + cached
free       = max(total_ram - measured, 0)     // "Free & available"
```

Stacked-bar guarantee: normally the five RAM slices sum to exactly `total_ram`.
If counter overlap ever makes `measured > total_ram`, scale the four measured
slices proportionally to fill `total_ram` and set `free` to zero. Covered by a
fixture test with a synthetic overlapping counter set.

`memoryPercent` is **redefined** by this section: used = wired + appMemory +
compressed over total. Cached files are reclaimable and benign; counting them
as "used" is the panic the reference project exists to fix. Our current
active+wired+compressed formula over-counts (active includes file-backed
pages) and is replaced.

Tolerance: reconstructed grouping, so document **±5% of total RAM per
category** against Activity Monitor on a steady system. The reconciling `free`
remainder keeps the total honest when a bucket drifts.

UI mapping: Memory Utilization band gains the composition bar (wired / app /
compressed / cached / free) with plain-language labels; swap is a separate
trend, never stacked into RAM.

## 2. Memory pressure index (0-100)

Discrete kernel level from `sysctl kern.memorystatus_vm_pressure_level` owns
the band; continuous signals position inside it. The index can never read calm
while the kernel says critical.

```
levelFloor(normal) = 0, levelFloor(warning) = 34, levelFloor(critical) = 67
bandSpan = 33
compressionSignal = min((compressed / total_ram) / 0.5, 1)
swapSignal        = min(swap_used / total_ram, 1)
growthRate        = max(load - previousLoad, 0) / secondsSinceLastTick
trendSignal       = clamp(growthRate / 50_000_000, 0, 1)   // load = compressed + swap
signal            = clamp(0.5 * compressionSignal + 0.3 * swapSignal
                          + 0.2 * trendSignal, 0, 1)
index             = levelFloor(level) + signal * bandSpan
```

Implementation notes:

- Pure function `computePressureIndex(level, compressed, swap, growthRate)`.
  Unit-tested with the worked example: 18 GiB RAM, warning, 2 GiB compressed,
  1 GiB swap, 10 MB/s growth gives ~39.5.
- Trend uses wall-clock deltas from sampler inter-tick state, never assumed
  ticks. First tick has no previous load, so the trend term is 0.
- Transitions are detected by comparing the level across ticks in sampler
  state (no dispatch source needed for v1); the last transition timestamp is
  kept for future Flight Recorder annotations.
- Raw values are 1 = normal, 2 = warning, 4 = critical (matching the dispatch
  memory-pressure flags, confirmed against the studied reference). Any other
  value is `Unavailable`, never guessed. If the sysctl is absent, the whole
  index is `Unsupported`.

## 3. SMC thermals (sudoless reads)

Apple leaves SMC reads open: no root, no entitlement. Open the AppleSMC user
client once via IOKit, enumerate keys once, then sweep the discovered set.

Discovery (pattern-based, validated by type/size metadata):

- Accept: `Tp*`/`Te*` (CPU die), `Tg*` (GPU die), `TB0T/TB1T/TB2T`
  (battery), `TH0*` (SSD). Fans: `FNum` count, then per-fan actual (`Ac`),
  target (`Tg`), min (`Mn`), max (`Mx`) for every reported fan.
- Reject: `TV*` (voltage rails, not die), `Ta0*` calibration offsets,
  `Tz1*` dead zones, `Tf*` and anything unidentified.
- Decode `flt` (LE float) and `ioft` (64-bit fixed point / 65536).
- Sanity filter per value: drop readings <= 10 C or >= 110 C. Retain
  recognized keys by valid metadata across sweeps; a temporarily invalid
  value neither triggers a rescan nor erases a known key. Missing domains
  retry discovery at most once per 5 minutes. Check SMC result codes and
  response sizes so a failed read can never become a successful zero.

Metrics (max, not average: users read "CPU temp" as hottest core, matching
iStat/Stats conventions):

- CPU die = max of accepted `Tp*`/`Te*` (keep average as secondary stat).
- GPU die = max of accepted `Tg*` (`flt` only).
- SSD = max of `TH0*`; battery = max of `TB0T/TB1T/TB2T`.
- Fans = per-fan actual/target/min/max (0 RPM at idle is normal, not an
  error; fanless Macs report no fans, not zero fans).
- Thermal pressure = `NSProcessInfo.thermalState` (nominal/fair/serious/
  critical), observed push-based; the "is macOS actually throttling" signal
  raw temperatures cannot give. Needs a small `.mm` file (see §8).

Cadence and cost: temperatures move slowly, so this is a 5 s slow provider
with internal self-throttle. Reference cost ~119 us/key makes a ~75-key
sweep ~9 ms; our budget is a sweep under 10 ms at 5 s cadence (< 0.2% of
one core), measured and logged, not assumed. Sudoless operation is asserted
by running the live smoke test as a normal user.

## 4. Power via IOReport (runtime-bound SPI)

Per-domain watts from the IOReport "Energy Model" counters, the same source
`powermetrics` uses. IOReport is Apple SPI (not in the link stub), so bind
it at runtime exactly like the reference: `dlsym(RTLD_NEXT, ...)` for each
function, wrapped in one tiny self-contained `IOReportBindings` class that
exposes `isAvailable`. If any required symbol is missing, every IOReport
reading is `Unsupported` with the reason; the app never links the private
framework and never crashes on its absence.

Subscription groups: "Energy Model" (CPU/GPU/ANE energy), "GPU Stats"
(P-states, residency, engine counters; see §5), "PMP" bandwidth
(`AGX RD`/`AGX WR`). Energy counters are monotonic mJ: watts =
delta_mJ / 1000 / wall_seconds, first sample `Pending`, counter reset
`Unavailable` with a history gap (our existing `counterRate` semantics).

Metrics:

- Whole-Mac watts + signed battery flow (voltage x current; positive
  charges, negative drains). An adapter's rated wattage is never presented
  as draw. Desktop Macs show draw only; no invented charge/runtime.
- Per-domain watts where channels exist (CPU, GPU, ANE).
- Battery temperature from the gas gauge; health/cycles are a later depth
  layer, not this track.

Runtime estimate discipline (when we add it): prefer the macOS estimate;
the fallback needs 3+ minutes of steady discharge, resets on
charge/adapter/pack-change/30 s gaps, refuses low/uneven draw and
beyond-7-day values, and forecasts are drawn dashed and never stored as
recorded data.

## 5. GPU rules (aggregate-only, awake vs busy)

- Aggregate only. IOReport exposes one whole-GPU channel and P-state splits,
  never per-core accounting; firmware spreads every command buffer across
  all cores. Document this in the UI detail string. No per-core GPU, ever.
- Utilization = busy-time share; awake = 100 minus the OFF-state share
  (includes waiting-for-work time). A missing or invalid OFF state stays
  unknown instead of appearing as 100% awake.
- Clock from the pmgr IORegistry `voltage-states9` frequency table (LE
  UInt32 Hz/mV pairs, leading 0 Hz OFF entry) combined with `GPUPH`
  residency: residency-weighted mean of awake states. Refuse (do not
  guess) when over 1% of awake time sits in states the table cannot name.
  No table means `Unsupported`; the `powermetrics`/helper path is out of
  scope because it needs root.
- Limits (best effort): classify only plain-meaning `PWRCTRL` controller
  states and `PMU_RC` thermal (`_TH`) vs electrical (`_EMT`) reasons;
  unknown names are shown raw, never interpreted. "Limited time" is the
  share in thermal/power/performance-limit states.
- Work mix (CDM/FRG/GTP engine counters, switch histograms, busy/idle
  histograms) and health counters are stretch goals after the headline
  utilization/clock/power/limit numbers land. Histogram delta trap: an
  empty bucket's sum is `INT64_MIN`, not 0; skip empty buckets.

## 6. Snapshot mapping

`MetricsSnapshot` gains macOS-populated groups (other platforms fill what
their providers support and mark the rest honestly):

- `memoryTaxonomy { wired, compressed, app, cached, free, swapUsed, total }`
  (bytes) alongside the redefined `memoryPercent` (§1).
- `memoryPressureIndex` (`Reading`, 0-100) + discrete `pressureLevel`
  (normal/warning/critical) + last-transition timestamp (§2).
- `thermal { cpuDieC, gpuDieC, ssdC, batteryC }` (`Reading` each),
  `fans[] { actualRpm, targetRpm, minRpm, maxRpm }`, `thermalPressureState`
  (nominal/fair/serious/critical) (§3).
- `power { macWatts, cpuWatts, gpuWatts, aneWatts, batteryFlowW }`
  (`Reading` each) (§4).
- `gpu { utilization, awake, clockMHz, limitedShare }` (`Reading` each)
  (§5).

Every new `Reading` follows the existing states: first delta `Pending`,
reset/failure `Unavailable` with reason and a history gap, absent API
`Unsupported`, refused inference `Unavailable` (e.g. unnamed clock states).

## 7. Required core change: slow cadence + timestamped history

§3-§5 are slow providers (5 s) alongside the 1 s fast path. Two consequences:

1. The sampler schedules slow sweeps on their own cadence (time-based, not
   tick-count-based) and never blocks the fast path on a sweep. Stale slow
   values are labelled with sweep age in their detail string.
2. History must become timestamped `(t, value?, state)` samples instead of
   slot-per-tick. A 5 s series recorded into 1 s slots would either invent
   density (repeats) or fake gaps; timestamped samples record exactly what
   was measured, when. This also hardens wall-clock honesty for all series.

## 8. Build changes (Apple only)

- Enable `OBJCXX` and add one small `.mm` file for `NSProcessInfo`
  thermal state observation. Everything else stays C/C++.
- Link `IOKit` and `Foundation` on Apple. IOReport stays runtime-bound
  (`dlsym`); it is never linked.

## 9. Test plan (no root, no live system)

- Taxonomy fixtures: counter vectors for normal/overlap/empty cases, exact
  bar-sum guarantee, Activity Monitor tolerance note.
- Pressure index: worked-example vectors per band, trend leading behavior,
  unknown-level refusal.
- SMC decode fixtures: `flt`/`ioft` payloads, reject-list keys (`TV*`,
  offsets, dead zones), malformed payloads, invalid values, missing-domain
  retry limit, all through an injected transport fake.
- IOReport fixtures: channel dictionaries to watts/residency/MHz, absent-
  symbol path to `Unsupported`, unnamed-state clock refusal, empty-bucket
  histogram trap.
- Frequency-table decode fixtures incl. the leading OFF entry.
- Live opt-in smoke (normal user, asserts sudoless): each provider returns
  Available-or-honest-reason; sensor warnings allowed, failures not.

## 10. Explicit non-goals for this track

No `powermetrics`/root helper, no per-core GPU, no SMC writes (fan
control), no per-process energy attribution, no battery health/cycle
history, no ported Swift code. Per-process CPU/GPU attribution stays on
the `proc_pidinfo`/`proc_pid_rusage` plan already in `DESIGN.md`.

## 11. Cross-platform follow-ups (not this track)

- Windows/Linux memory taxonomies mapped into the §1 buckets.
- Pressure-index equivalents: Linux PSI averages, a Windows queue/page
  derived index, same 0-100 semantics with published formulas.
- The `dlsym` optional-provider pattern becomes our standard for NVML
  (Linux), PDH GPU Engine (Windows), and any future SPI.
- A `--probe-sensors` CLI flag so users contribute hwmon/SMC dumps and
  grow sensor coverage without us owning every machine.

## 12. Ported formulas: Linux and Windows

Same 0–100 index scale and same taxonomy buckets, with published
per-platform derivations. `MemoryTaxonomy.complete` is true only when
every bucket was measured; the UI renders the composition bar only then.

**Linux taxonomy** (`/proc/meminfo`, all in bytes):

```
wired      = SUnreclaim + KernelStack + PageTables   (kernel-pinned approx)
compressed = Zswapped                                 (0 when not reported)
app        = AnonPages + Shmem
cached     = Cached + Buffers + SReclaimable
free       = derived remainder (never MemAvailable here)
swap       = SwapTotal - SwapFree
```

Bucked through `finalizeTaxonomy`, so the bar-sum guarantee holds. The wired
bucket is a documented approximation of kernel-pinned memory, in the same
spirit as the reconstructed macOS grouping.

**Linux pressure index:** PSI memory `some avg10` directly (0–100,
kernel-measured stall share, inherently smoothed). Detail names the source.
No PSI (kernel < 4.20, disabled, or containers without it) is `Unavailable`.
Level is derived from the index with `levelForIndex` (≤33/≤66 edges).

**Windows taxonomy** (documented APIs only, via `computeWindowsMemoryTaxonomy`):

```
total      = ullTotalPhys
avail      = ullAvailPhys                      (standby + free + zero)
standby    = PDH Standby Cache Reserve + Normal Priority + Core Bytes
modified   = PDH Modified Page List Bytes
cache      = PDH Cache Bytes (system file-cache working set)
wired      = GetPerformanceInfo KernelNonpaged (lower bound of wired kernel)
compressed = PDH Process(Memory Compression) Working Set (joins the gate)
app        = used - wired - compressed - modified - cache (saturating)
cached     = standby + modified + cache
free       = derived remainder (== available - standby when counters agree)
swap       = Paging File(_Total)% Usage x pagefile bytes (0 when pageless)
```

Bucked through `finalizeTaxonomy`, so the bar-sum guarantee holds; counter
skew lands in the scale branch. PDH priming keeps the first tick incomplete,
and any failure degrades to total-only — the bar appears from the second
sample on. The compressed store has no documented size query; the standard
proxy is the Memory Compression working set, read here through PDH (process
handles to that pseudo-process are refused, so the sampler's own process
list reports it at zero).

**Windows pressure index:** `max(used%, commit%)` where commit is
`GetPerformanceInfo` CommitTotal/CommitLimit. Commit near the limit means
allocation failures are imminent even when RAM looks free, so the maximum
names the binding constraint; the detail string shows both legs. Level is
derived with `levelForIndex`. If the commit query fails, used% alone backs
the index with that stated in the detail.

## Implementation status

- [x] §1 memory taxonomy core + provider (pure logic tested on all
  platforms; macOS source validated by mac CI).
- [x] §2 pressure index core + provider (same validation split).
- [x] §3 SMC thermals: pattern discovery (targeted probes plus a one-shot
  full-enumeration fallback when probing finds no die keys), `flt`/`ioft`
  decode, max-not-average domains, per-fan telemetry, push-polled thermal
  pressure state. Sweeps run at most every 5 s; between sweeps the last
  values are served from cache until §7 timestamped history lands.
- [x] §4 IOReport power: runtime `dlsym` bindings, Energy Model watts per
  domain plus the CPU+GPU+ANE sum, signed AppleSmartBattery flow. No link
  dependency; absence is `Unsupported`, never a crash.
- [x] §5 GPU: IOAccelerator utilization, IOReport awake share, pmgr-table
  residency-weighted clock with unnamed-state refusal, CLTM limit share.
- [x] §7 timestamped history: 60 s rolling window, absence-means-gap,
  adaptive 3x-median gap breaks, Temperature/Watts chart scales.
- [x] UI display: taxonomy bar + pressure/swap detail (Summary memory
  band, Performance memory detail), Temperature/Power/GPU Performance
  subsystems with honest unavailable states where providers do not exist.
- [x] Per-process enumeration on all three platforms (Windows Toolhelp,
  macOS libproc taskinfo, Linux /proc) with PID+start identity, shared
  CPU-delta tracker, and the Summary top-process table.
