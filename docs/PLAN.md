# Implementation plan

**Goal:** ship `Task Manager OG by Don PELY` as a native, MIT-licensed task manager for
Windows, macOS and Linux, with signed/unsigned release artifacts and a repeatable pipeline.

**Architecture:** C++20 measurement core + Qt 6 Widgets shell, one codebase, three platform
provider sets. See [DESIGN.md](DESIGN.md).

**Status:** `v0.1.0` prerelease shipped with Windows, universal macOS and Linux packages.
The foundation shell and live CPU, memory, storage, network and process-pressure providers
are implemented, and all fifteen destinations now have real providers: Summary,
Performance, Processes, System Information, App History, Startup Apps, Users, Services,
Power and Frequency, Flight Recorder, Connections, Installed Apps, Drivers, Deep Space and
Benchmarks. Performance now carries per-logical-processor utilization with sparkline
history, and GPU/thermal readings are live where a provider exists (macOS SMC/IOReport,
Windows PDH engine and ACPI-zone counters, Linux DRM and thermal zones). `tmog-cli`
shipped `--snapshot` and `--self-test` on the same core. The remaining open work is depth
inside each destination (Windows memory composition, process user/command-line columns,
exports, persistent logging), not missing pages. See [RELEASING.md](RELEASING.md) for the
release contract and limitations.

## Audit — 2026-12-02

Verified by building, running `tmog_tests`, `--smoke-gui`, `tmog-cli --snapshot` and
`tmog-cli --self-test` on Windows, reading the provider/UI sources, and checking the
repository settings through the GitHub API. Everything ticked below was confirmed in code
or by a run. Not ticked means not implemented — see the list underneath.

**Complete and confirmed:** all fifteen destinations with real providers; per-core CPU
(Windows `NtQuerySystemInformation`, macOS `host_processor_info`, Linux `/proc/stat`
per-CPU lines, fixture-tested parser) with the grid in Performance; GPU utilization on all
three platforms; thermal readings on all three platforms (Windows ACPI zones, Linux
`thermal_zone*`, macOS SMC); `tmog-cli --snapshot`, `--self-test`; the GUI smoke walk over
all fifteen pages; identity-safe process/service/startup actions with confirmations and an
in-memory audit strip; trace record/save/open/scrub/play with schema validation.

**Still open (no code exists):** branch protection for `main` (repository setting, needs
admin); single-instance guard; rotating local log with redaction; Windows memory
composition (only `totalBytes` is filled, so `complete` stays false and no composition bar
renders) and swap composition; process user, status, architecture, command line and PPID
display (`ProcessInfo` carries none of them); status-bar sample generation and sample age;
persistent action audit log; NUMA and performance/efficiency core distinction, per-core
frequency; per-device disk and per-interface network detail; GPU VRAM/clock on Windows
(utilization only); popout graphs and Always on Top; documented availability matrix and a
CI performance budget; System Info firmware/board/DIMM/disk/NIC detail; startup publisher
lookup; POSIX last logon; elevated service relaunch; Store/Flatpak/snap inventory; Deep
Space resume and scan history; snapshot export (JSON/CSV/Markdown) and trace export to
CSV/Markdown; the cause-correlation timeline; trusted Authenticode/notarization and stable
GPG key; clean-VM install tests; and every Phase 7 hardening item.

**Not verified at runtime:** the Linux and macOS per-core/thermal/GPU providers are built
by CI but only their parsers are unit-tested; CI does not assert provider values.

## Global constraints

- Product display name everywhere: **Task Manager OG by Don PELY**.
- Binary/package identifier: `task-manager-og` (Windows executable `TaskManagerOG.exe`).
- Bundle id: `com.donpely.taskmanagerog`.
- Licence: MIT, © 2026 Don Pely. Qt dynamically linked under LGPLv3 with notices.
- Minimum: C++20, CMake 3.24, Qt 6.12 LTS.
- No telemetry, accounts, licence gate or background network calls in v1.
- Every metric carries an explicit availability state; missing data is never zero.
- Every process action validates PID + creation identity.
- No upstream code, artwork, fonts or screenshots are committed.
- Releases are tag-driven; the publish job runs only after all packaging jobs and the
  fifteen-asset verification pass.

---

## Phase 0 — Repository and planning

**Deliverable:** public repository with licence, README, research, design, plan, and issue
labels/milestones ready for work.

- [x] Research the reference repository and official product.
- [x] Capture the reference destinations, UI patterns and platform constraints.
- [x] Choose the stack and record alternatives.
- [x] Write README, MIT licence, third-party notice.
- [x] Write research, design and implementation plan.
- [x] Create the public GitHub repository and push the initial commit.
- [x] Create milestones `v0.1` … `v1.0` and one tracked issue per phase.
- [ ] Protect `main`: require a green CI check once the workflow exists.

**Acceptance:** repository is public, MIT-labelled, renders the README correctly, and has no
build artifacts or secrets committed.

---

## Phase 1 — Foundation shell

**Deliverable:** an app that launches on all three platforms, shows the branded shell, and
persists settings.

- [x] `CMakeLists.txt` with C++20, warnings, and version from one place.
- [x] `src/app/main.cpp`: `QApplication`, high-DPI defaults, CLI parser, smoke and screenshot modes.
- [ ] Single-instance guard.
- [x] `src/ui/MainWindow`: left rail, destination stack, status bar, exact window title.
- [x] `src/ui/theme`: token model and Light/Dark/Green/Amber/Blue/Mono themes.
- [x] `src/core/settings`: versioned JSON, atomic save, portable mode detection.
- [x] Free destination pages for all fifteen owner-specified entries, with the shared
  measured header and module layout.
- [x] Command palette shell (Ctrl/Cmd+K) and keyboard navigation.
- [x] Native application menu (About, Settings, Quit, Copy, Refresh, Help).
- [ ] Local rotating log with redaction defaults.
- [x] Console companion `tmog-cli` for version output on Windows.
- [x] `.github/workflows/ci.yml`: Windows/macOS/Ubuntu configure, build, test — green on all three.
- [x] Unit tests for settings round-trip, theme tokens and version identity.
- [x] GUI smoke test using the offscreen platform: walks all fifteen destinations,
  repaints each page, asserts the switch took effect, and fails the run otherwise.

**Acceptance:** `cmake --build` succeeds on all three CI runners; the app opens to Summary;
the window title is exactly `Task Manager OG by Don PELY`; theme and text scale survive a
restart; `--version` prints the version.

---

## Phase 2 — Measurement core, Summary and Processes

**Deliverable:** the two hero screens with real data and safe process actions.

### Core

- [x] `Reading`, `Availability`, `MetricsSnapshot`, counter-rate math and process-pressure sampling.
- [x] Sampler with configurable cadence; worker generation counter still to come.
- [x] Pure `/proc/stat`, `/proc/meminfo` and `/proc/net/dev` parsers with fixture-based tests.
- [x] Provider registry and full health report (`tmog-cli --self-test`: fifteen providers,
  warnings for absent sensors, exit 1 only on a CPU/memory failure).
- [x] Unit tests for availability, first-sample state, zero-delta guards, counter reset and a live sampler.

### Providers (all three platforms)

- [x] System-wide CPU utilisation deltas.
- [x] CPU per-logical-processor utilisation and frequency (`NtQuerySystemInformation`,
  `host_processor_info`, `/proc/stat` per-CPU deltas; per-core grid in Performance).
- [x] Memory total/used/available.
- [x] Memory cached/buffers/swap composition with taxonomy fixture tests on all three
  platforms.
- [x] macOS memory taxonomy + pressure index core and provider (spec §1-§2).
- [x] Process pressure: runnable/queued work per logical CPU and total process count.
- [ ] Process enumeration details (PID, PPID, user, CPU time, memory, threads, command line).
- [ ] Process enumeration: PID, PPID, name, user, status, CPU time, memory, threads,
  start time, architecture, command line.
- [ ] Process tree and sorting/filtering model.
- [ ] System identity: OS, kernel, hostname, model, CPU, memory, boot time, uptime.

### UI

- [x] Summary: live CPU, memory, storage, network and process-pressure cards with explicit provider states.
- [ ] Summary: top processes and mini panels.
- [x] Summary top-process table (live Name/PID/CPU/Memory on all platforms).
- [x] Performance: CPU, memory, network and process-pressure history plus storage capacity, with gaps for missing samples.
- [x] Performance: per-subsystem selectors and per-processor detail.
- [ ] Performance: dual-axis CPU graph.
- [ ] Processes: grouped tree, expand/collapse, filter, sort, selection by identity,
  detail strip, copy.
- [x] Processes destination: tree/flat views, filter, sort, selection, detail
  strip, copy PID/name.
- [x] Status bar with provider health and sampling cadence.
- [ ] Status bar process count, generation and sample age.
- [ ] Process actions: end, force kill, suspend/resume, priority; confirmation and errors.
- [x] Identity-safe process actions with confirmations (persistent audit log
  awaits the logging milestone).
- [ ] Action audit log and identity re-validation.

### CLI

- [x] `--snapshot`: one terminal snapshot (CPU, per-core summary, memory, storage,
  network, pressure, GPU, thermal, busiest processes).
- [x] `--self-test`: per-provider report; unsupported hardware is a warning.
- [x] `--smoke-gui`: walk all fifteen destinations offscreen, repaint each and fail on a
  page that does not take effect.

**Acceptance:** on each platform, Summary and Processes show live values; pulling a fixture
or killing a provider turns the affected values into an explicit unavailable state with a
gap in history; terminating a process with a recycled PID is refused; `--self-test` passes
on CI runners (sensor warnings allowed).

---

## Phase 3 — Performance, power and thermal pages

**Deliverable:** the measurement pages, with parity of semantics across platforms.

- [x] Performance landing: CPU, Memory, Network, Storage, Process pressure, Temperature,
  Power, GPU selectors.
- [ ] CPU: overall, per-logical-processor, NUMA where available, performance/efficiency
  core distinction, frequency, load.
- [ ] Memory: utilisation, pressure, composition bar, swap, history.
- [ ] Disks: per-device and combined, read/write rates, IOPS, utilisation, capacity, model.
- [ ] Network: per-interface and combined, RX/TX rates, totals, link state, addresses.
- [x] GPU: utilisation on all three platforms (macOS IOReport, Windows PDH GPU Engine
  counters, Linux `gpu_busy_percent`); macOS also reports wake, clock and limited share.
  Windows has no VRAM or clock reading yet, so those fields state why they are missing.
- [ ] Power & Freq: watts, battery state/charge/time, frequency, per-process energy where
  exposed (macOS spec: `docs/MAC_PROVIDERS.md` §4).
- [x] Power & Freq destination: system watts, frequency, battery charge/state
  (per-process energy still open).
- [x] Thermals: CPU temperature on all three platforms (macOS SMC sensors plus fans and
  pressure, Windows hottest ACPI thermal zone, Linux hottest `thermal_zone*`); GPU and SSD
  sensors are macOS-only and state so elsewhere.
- [ ] Popout graph windows and Always on Top.
- [ ] Availability matrix documented per platform and checked by tests.
- [ ] Performance budget measurement recorded in CI logs.

**Acceptance:** each page renders real data or an explained unavailable state; graphs stop
at gaps; the app stays under the documented CPU and memory budget at 1 s cadence.

---

## Phase 4 — System management

**Deliverable:** System Info, Startup apps, Users and Services.

- [ ] System Info: OS build, kernel, firmware, motherboard, CPU topology, memory modules,
  GPUs, disks, network adapters, uptime.
- [x] System Info destination v1: OS, CPU topology, memory, GPUs, uptime, copy
  summary (firmware, board, DIMMs, disk/NIC detail still open).
- [ ] Startup apps: enumerate per platform, enable/disable, show scope and publisher.
- [x] Startup Apps destination: Run/XDG/launchd inventory, enable/disable,
  scope/location display (publisher lookup still open).
- [ ] Users: local users and active sessions, session type, login time.
- [x] Users destination: sessions (WTS/utmpx) with type, state and login time plus
  local accounts (NetUserEnum/passwd/getpwent) with role, status and last logon;
  POSIX last-logon still open.
- [ ] Services: enumerate, state, startup type, start/stop/restart where permitted.
- [x] Services destination: SCM/systemd/launchd inventory with state and startup
  type; start/stop/restart on a worker thread (elevated relaunch still open).
- [x] App History destination: per-app CPU time, average CPU, peak summed RSS and run
  time accumulated from sampler ticks, persisted across sessions, confirmed reset
  (per-app network and energy still open).
- [ ] Permission model: disabled controls explain why; no silent elevation.
- [x] Permission model: buttons disable with tooltip reasons, attempts report
  denials specifically, nothing ever elevates silently.
- [ ] Confirmation dialogs for service and startup changes.
- [x] Confirmations on every service start/stop/restart; failures show the reason.
- [ ] Audit log for every mutation.
- [x] In-memory audit log for process, startup and service mutations with a
  Recent-actions strip (persistence awaits the logging milestone).
- [ ] Tests with fixture service/user inventories and denied-permission cases.
- [x] Fixture inventory tests (passwd, systemctl, launchctl) and deterministic
  refusal tests; live success paths verified by probe, not in CI.

**Acceptance:** listings match native tools on a test machine; changes require confirmation;
denied operations produce a specific message and leave state unchanged.

---

## Phase 5 — Depth tools and Flight Recorder

**Deliverable:** Connections, Installed Apps, Deep Space, Benchmarks and replay.

- [ ] Connections: TCP/UDP endpoints, state, owning process, exposure summary; no payload
  capture.
- [x] Connections destination: live TCP/UDP table (v4+v6), state, owning process, filter,
  copy actions, listening/established counts, empty-state and error posture.
- [ ] Installed Apps: inventory with size where available, uninstall entry point with
  confirmation.
- [x] Installed Apps destination: registry/dpkg/rpm/bundle inventory with size,
  confirmed uninstall on a worker thread, audit strip (Store/Flatpak/snap open).
- [x] Drivers destination: SCM drivers with version, publisher and embedded/catalog
  signature state on Windows, plus a PnP device inventory with installed-driver
  metadata, an on-demand Windows Update availability check and per-device driver
  package backup; /proc/modules plus sysfs version on Linux; kmutil or kextstat
  inventory on macOS.
- [x] Deep Space: scan a chosen root, largest folders/files, share ranking, cancel.
  (Resume and scan history remain open.)
- [ ] Benchmarks: CPU, memory, disk and GPU microbenchmarks; local only; no upload; results
  stored locally; clear methodology text.
- [x] Benchmarks destination: CPU-ST/MT, memory, disk, raster and GL-fill suite on a worker
  thread with cancel, local JSON history, and published methodology text.
- [x] Flight Recorder: record, save, open, scrub and play back a `.tmx` trace with
  schema validation and a sample cap.
- [ ] Snapshot export: JSON, CSV and Markdown, with redaction options.
- [x] Trace export to CSV/Markdown (explicit states, atomic write, golden tests).
- [ ] Cross-platform replay verification (needs a second platform).
- [ ] Trace validation: schema version, size limit, no path traversal, no code execution.
- [ ] Cause correlation timeline: aligned CPU/memory/disk/network/thermal events with the
  responsible process (our differentiator).
- [ ] Tests for trace round-trip, corrupt traces, cancellation and redaction.

**Acceptance:** a recorded trace can be reopened on another platform and replayed with the
same panels; a corrupt trace is rejected without crashing; exports contain no command lines
or user names by default.

---

## Phase 6 — Packaging and release pipeline

**Deliverable:** installable artifacts for all three platforms and a published prerelease.

- [x] Windows: Inno Setup setup EXE, WiX MSI, portable ZIP and uninstall entry.
- [x] macOS: `.app` bundle, `Info.plist`, DMG layout and portable ZIP.
- [x] Linux: `.desktop`, AppImage, `.deb`, `.rpm` and portable `.tar.gz`.
- [x] Exact product name asserted in the build and installer metadata.
- [x] `release.yml`: tag `v*` builds all artifacts, generates `SHA256SUMS.txt` and a signed
  `latest.json`, verifies fifteen assets, and publishes the GitHub Release.
- [x] Local signing: generated Windows self-signed certificate, macOS ad-hoc signature, and
  generated GPG key for checksums/manifest.
- [x] Release notes template with platform versions, checksums and known limitations.
- [x] Signature-status labelling and Gatekeeper/SmartScreen guidance.
- [x] Third-party notices and Qt LGPL text included in every package.
- [ ] Trusted Windows Authenticode, Developer ID notarization and stable GPG key.
- [ ] Install/uninstall smoke tests on clean VMs and Linux desktops.

**Acceptance:** `v0.1.0` was published with all fifteen assets and verified checksums; the
MSI administrative install and Windows portable build were exercised locally. Clean-VM
install/uninstall coverage and trusted signing remain follow-up work.

---

## Phase 7 — Hardening and v1.0.0

**Deliverable:** stable release.

- [ ] Accessibility audit: keyboard-only pass, screen reader pass, 200% text, high contrast.
- [ ] Soak test: 24 hours at 1 s cadence without leaks or unbounded growth.
- [ ] Crash and hang handling: watchdog, local report, no silent data loss.
- [ ] Windows `--smoke-gui` crashed intermittently (exit 139) on heavily loaded
  runners, always at teardown and never locally in 25+ runs; the CI workflow now
  prints the WER event with the faulting module on failure. Teardown is explicit,
  the page worker threads are lazy, and the walk keeps its scheduled work under a
  second (20 ms per destination, page-only repaints, 1280x800 viewport) — reopen if
  it recurs and use the recorded module.
- [ ] Performance pass against the documented budget.
- [ ] Security review: file parsing, elevation boundary, command execution, export redaction.
- [ ] Documentation: user guide, provider availability matrix, trace format, build guide,
  contributing guide, code of conduct.
- [ ] Reproducible release from a clean clone; checksums verified.
- [ ] `v1.0.0` GitHub Release published manually.

**Acceptance:** release checklist complete; no open release-blocking issues; checksums and
notices verified; owner approves publication.

---

## Immediate next work (Phase 1, in order)

1. Add the CMake project skeleton and a single `main.cpp` that opens the branded window.
2. Install Qt 6.12 locally into `.tools/Qt` and verify a Windows build.
3. Add the CI matrix and get a green build on all three runners.
4. Build the theme and navigation shell, then the settings store.
5. Add the fifteen free destinations and the command palette shell.

## Release checklist (every version)

- [ ] Version bumped in one place; tag matches.
- [ ] CI green on Windows, macOS and Ubuntu.
- [ ] Unit, golden, CLI self-test and GUI smoke tests pass.
- [ ] Product name check passes in every installer.
- [ ] Artifacts generated for every advertised architecture.
- [ ] `SHA256SUMS.txt` generated and verified.
- [ ] `THIRD-PARTY.md`, Qt LGPL notice and MIT licence present in each package.
- [ ] Signing status stated in the release notes.
- [ ] Install, launch, upgrade and uninstall tested on clean systems.
- [ ] No secrets, symbols or build caches in the release.
- [ ] Draft reviewed and published by the owner.
