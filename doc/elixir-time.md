# ElixirTime

ElixirTime is the deliberately small PineTime firmware on the
`firmware/elixir-time` branch. It is based on the upstream InfiniTime `1.16.1`
tag, with `upstream` kept as the official repository remote.

The device continues to use the established InfiniTime BLE device identity for
phone compatibility. The Device Information service reports software revision
`ElixirTime` and candidate firmware revision `1.16.14`. The Terminal face
shows `elixir@time`. The preceding normal candidate was `1.16.13` and the
archived corrected baseline study used `1.16.12`.

The `research/baseline-validation` branch starts from baseline `cd4ef8d6`
(`1.16.9`). It retains that estimator and its study protocol 3, with focused
corrections for the negative failure sentinel, spectral-reset handling,
message-independent sampling deadlines, task/interrupt queue dispatch, and
reading age/expiry. It does not include PPGv2 or the later upstream maintenance
changes. Keep its captures labelled `baseline-fixed-1.16.12` rather than pooling
them with the original baseline. Use the recorder from this same checkout;
the protocol 4 recorder on `research/ppgv2` is incompatible.

## Product choices

ElixirTime builds these user-facing features:

- The Terminal watch face only. Existing settings may name an upstream face,
  but the app safely falls back to Terminal without rewriting persisted data.
- Alarm, timer, stopwatch, steps, and background heart-rate sampling managed
  from Settings.
- Notifications, time synchronisation, standard OTA DFU, the file service,
  flashlight, battery information, firmware validation, and all core settings.

It does not build or register the Music, Navigation, or Simple Weather BLE
services. It also excludes Paint, Paddle, 2048, Dice, Metronome, Calculator,
the weather app and setting, the Motion app, and the unused upstream watch
faces. Their upstream source remains in the repository, unbuilt, so an
upstream merge stays reviewable.

Three null controller pointers remain in the display-controller aggregate only
because InfiniSim compiles all upstream screen sources. They are compatibility
hooks for those excluded traits, not live services or app registrations. A
simulator-only zero-sized weather-font stub lets those unreachable upstream
weather sources link without adding the weather font to the watch build.

`Settings` keeps the complete upstream persisted-settings layout, including
fields used by removed features. Do not delete or reorder those fields: the
layout is compatibility data, and unused values are harmless.

## Heart-rate behaviour

The HRS3300 supplies a best-effort PPG estimate. A result is fresh only when
a new analysis passes the existing peak-quality gates and returns a positive
baseline BPM. A positive average retained after a rejected analysis is not a
new reading. Scheduled publication additionally requires the complete window
described below; zero and negative sentinels are never readings. The latest
completed reading is retained and classified as:

- **fresh** for 30 seconds;
- **stale** for the following 90 seconds, visibly marked with `~` and an age
  shown as `+34s` (or compact whole minutes such as `+1m`) while the face is
  awake;
- **unavailable** after two minutes, or before the first valid reading.

This is a display/data-quality improvement, not a claim of clinical accuracy.
The PPG implementation already averages consecutive valid spectra. ElixirTime
arms a selected background interval at boot or when it changes in Settings.
The first attempt begins after that full interval; Live begins immediately.
No manually started initial measurement is needed. `Settings -> Heart rate`
is the sole control surface: choose a sampling interval, `Live`,
or `Off (hide)`. The latter stops automatic sampling and removes the heart-rate
row from the Terminal face. There is no foreground heart-rate app or manual
start action.

Heart-rate acquisition is suspended whenever external power is present. This
uses the cradle-presence signal rather than the transient charging-current
signal, so it remains disabled after the battery reaches 100%. Docking stops
an active acquisition immediately; undocking begins a fresh configured
interval. The Terminal heart row is icon-led: a green heart means a fresh
reading; amber means stale or a degraded signal; a slow amber/orange pulse
means a real optical acquisition is active; grey means unavailable; and a grey
heart followed by the plug glyph means the cradle has suspended measurement.
The pulse is deliberately an acquisition indicator, never a simulated
physiological heartbeat. The row preserves the latest valid value as `~BPM`
with its age, or uses short `...`, `?`, and `--` states rather than verbose
labels.

The screen reports the acquisition condition rather than calling every failure
"not enough data": it distinguishes initial acquisition, unstable optical
signal, excessive ambient light, and an HRS3300 communication failure. A
scheduled sample has a 30-second attempt window. Intervals longer than that
retain their start-to-start cadence; a failed 30-second sample waits for the
next interval instead of restarting continuously. `Live` deliberately keeps
sampling until it is changed to another option or Off.

Scheduled acquisition in 1.16.14 requires three consecutive analyses whose
newest spectral peak passed the existing quality gates. Their end times
must fit within two seconds. A rejected analysis or sensor failure clears the
partial window. A retained positive average alone cannot renew a reading.
Live publishes each fresh baseline estimate and builds a rolling summary.

Tap the HR row for Latest, Window and History. Latest is the newest accepted
baseline output. Window shows the median and range of three overlapping
baseline outputs, their span and age. Freshness is measured from acquisition:
fresh through 30 seconds, stale through 120, then unavailable. The history
holds the last eight completed windows in RAM, newest first, with at most one
entry every 30 seconds in Live. Changing interval or docking ends the current
session. The details button pages through older entries, and normal back and
sleep controls work. Viewing details does not start a measurement.

A changed latest estimate can generate a standard HRS notification while
the phone is connected and subscribed. Equal estimates refresh the watch age
without a notification. A direct HRS read returns the retained BPM without
an age field. Gadgetbridge receipt times therefore cannot reconstruct every
acquisition or gap. The watch never replays its RAM history to the phone.

The Terminal face uses the built-in compact icon glyphs rather than long
`[LABEL]` prefixes. Its single top prompt and abbreviated status rows reserve
several display lines for future watch-local information. No Home Assistant
mode or multi-press button gesture is implemented yet: those need a defined
on-watch state model and remain outside the current firmware scope.

## Temporary HR comparison builds

`ELIXIR_HR_STUDY` is a disabled-by-default build option for bounded HR
comparisons. Candidate acquisition studies use the baseline estimator;
`research/ppgv2` remains a separate, parked experiment. Study telemetry
does not belong to normal ElixirTime firmware, does not change persisted
settings, and does not advertise a new service. A study build registers a
private, encrypted-control GATT service after the desktop connects. Its
20-byte indication record contains one acquisition-attempt outcome: accepted
baseline BPM or failure reason, PPG mean/range, compact accelerometer/step and
ambient context, power/mode flags, and a watch tick. Scheduled acceptance uses
the completed three-analysis window; Live reports the first fresh estimate
of an attempt. Neither the display median nor history enters study records.
Pass the verified study build provenance to the recorder so this policy is
kept separate from historical first-estimate results. It deliberately sends no
raw optical samples.

The HR task stores at most 128 such records in RAM. A normal BLE indication
confirmation only proves the desktop Bluetooth stack received a packet, so it
does not remove the oldest record. The Docker logger flushes and `fsync`s its
JSONL entry, then explicitly acknowledges that sequence; only then does the
watch discard it. Walking away therefore buffers completed windows; on return the logger
subscribes, then explicitly requests a flush after its durable-ACK handler is
ready. The standard Bluetooth Heart Rate Service remains live-only and never
replays cached values as if they were current. A reboot, power loss, or
ring-buffer overflow loses pending study records by design.

The recorder's duration is an on-watch capture lease. `START` carries that
lease, capped at 45 minutes because the FIFO is RAM-only. At expiry the watch
stops adding study records but preserves its FIFO for a later `FLUSH` and
durable ACK; it does not silently turn an out-of-range test into an unbounded
capture. If the watch is away, the Docker recorder's default 15-minute return
grace keeps it alive to reconnect, flush the retained FIFO, and send `STOP`
when the wearer returns. A longer return grace is safe when the desktop remains
awake, but it does not increase the capture lease or RAM capacity.

During an active study the Terminal Bluetooth row makes this visible without
adding a new screen: amber `buf` means the watch is collecting while the
desktop is absent; amber `hold` means its bounded capture is complete and its
FIFO is retained for recovery; blue `tx` / `ack` means an indication or host
acknowledgement is pending, and green `ok` means no record awaits host
acknowledgement. The code and its Docker-only recorder are documented in
[`scripts/hr-study/README.md`](../scripts/hr-study/README.md). The launcher is
the sole approved automated time sync: it starts the temporary DFU-only ITD
daemon, runs one explicit `itctl set time now`, stops that daemon, and only
then starts the recorder. Use `--no-sync-time` to skip that clock write.

Run the maintained recorder from this source repository. Private recordings,
manual counts, and timing notes belong under
`$HOME/Documents/dev-share/pinetime/study-sessions/`; set `ELIXIR_HR_DATA_DIR`
to override the recording destination. Machine-local values may be placed in
the ignored repository-root `.env.local` (copied from `.env.example`): the
command line overrides the inherited environment, which overrides that file.
The file is literal `KEY=VALUE` data and is never executed. Retained
application firmware and rollback archives belong under
`$HOME/Documents/dev-share/pinetime/firmware/`. These are local artifacts, not
files to publish in Git. The corrected baseline application archives are kept
in `firmware/baseline-1.16.12/study/` and `firmware/baseline-1.16.12/normal/`;
the upstream rollback application is in `firmware/upstream-1.16.1/`. Verify
the local `firmware/SHA256SUMS` before using a retained archive. The recorder
checks its private output directory before connecting or synchronising the
watch clock. Existing
`scripts/hr-study/data/` files are legacy data; that ignored path is no longer
the default for new sessions. A separate baseline worktree, standalone
recorder snapshot, and standalone launcher copies are not required.

## First upgrade and recovery checklist

The device inspected before this project was running InfiniTime `1.14.1`, but
its `/settings.dat` already used the `1.16.x` settings schema. A normal app
DFU to this branch should therefore preserve the existing configuration.

Before a *subsequent* OTA or file transfer on 1.16.x, open:

```
Settings -> Over-the-air -> Firmware & files -> Enabled
```

The inspected saved setting had this mode disabled. In 1.16.x that setting
also gates the DFU and file-system BLE services, so it must be enabled once
from the watch. Do not remove the OTA setting from ElixirTime.

InfiniTime's application clock is initialised from a build-time placeholder
after an application reboot; it needs an explicit BLE Current Time sync from a
phone companion or the bounded desktop tooling. The DFU-only desktop daemon
intentionally never syncs time as a side effect of a flash. The heart-rate
study launcher performs one explicit host-local time and timezone sync before
a normal test session, then stops that daemon before recording begins. This is
the appropriate place for that write; ordinary DFU and diagnostic sessions
must remain non-mutating.

For a first installation, keep a known-good upstream `.zip` and use the
normal application DFU route. Do not send a custom build until all of these
are true:

1. The application and recovery targets build successfully.
2. The generated DFU archive has been inspected and its checksum recorded.
3. The watch is seated securely on its charging dock; the phone/desktop DFU
   client can see it and it has enough battery. Do not begin or continue the
   long BLE transfer while it is off the dock, where movement can break the
   connection.
4. A recovery route is available if the app does not boot.

The included charging cable supplies power only; it is not a USB data, serial,
or SWD debug connection. The daily firmware deliberately leaves the RTT log
backend disabled, so there is no cable-based serial diagnostic channel.
Physical recovery/debugging needs suitable SWD pogo pins and a compatible
programmer; [Pine64's devkit wiring guide](https://wiki.pine64.org/wiki/PineTime_Devkit_Wiring)
documents the GND, SWDIO, and SWDCLK connections and warns not to connect a
debugger supply while the battery is attached. A separate SWD/RTT debug build
is the appropriate future route for raw sensor logs; the on-watch acquisition
states above are the safe diagnostic aid in normal firmware. See [SWD](SWD.md).

## Desktop diagnostics and companion boundaries

The normal long-term companion is the phone, not this development computer.
Use a desktop BLE connection only for a short, explicit diagnostic or DFU
session, and disconnect it afterwards so the phone can reconnect.

[ITD](https://git.elara.ws/Elara6331/itd) and its `itctl` command are useful
Linux diagnostics: they can read battery, heart rate, steps, and motion, set
the clock, and stream heart-rate or step notifications. `itctl` is a client of
the long-running `itd` daemon, however, rather than a direct one-shot BLE
tool. ITD's defaults reconnect, set the clock, send connection notifications,
and initialise companion services outside ElixirTime's scope.

Do not enable ITD as a login service. If it is used for a debugging session,
start it manually with this conservative configuration, then stop it at the
end of the session:

```toml
[conn]
reconnect = false

[on.connect]
notify = false
setTime = false

[on.reconnect]
notify = false
setTime = false

[weather]
enabled = false

[metrics]
enabled = false

[fuse]
enabled = false
```

The reviewed helper recipe and patch are tracked in
[`scripts/itd/`](../scripts/itd/README.md). They pin upstream ITD and preserve
the existing DFU-only customization without requiring a sibling checkout.
Its `ELIXIR_DFU_ONLY=1` mode starts the Bluetooth connection and local control
socket. It does **not** relay desktop notifications, initialise
music/calls/weather/metrics/PureMaps/FUSE, set the watch clock automatically,
or reconnect after a disconnect. Always use that mode for an ElixirTime
desktop session. The normal local control API remains available, including
mutating commands; this mode limits background behavior rather than API
capabilities.

Build once from the repository root:

```sh
./scripts/itd/build.sh
```

The build may download the pinned source, Go toolchain, and module
dependencies. It writes source, binaries, checksums, and build provenance to
ignored `.cache/itd/`, with `.cache/itd/current` pointing to the last completed
build. Go caches also live there by default. `ELIXIR_ITD_CACHE_DIR` selects an
alternative private cache location. The recipe never installs a service or
connects to the watch. See the helper README for building from an existing
ordinary source repository and reusing Go caches.

The temporary configuration is tracked as
[`itd-dfu-only.toml`](itd-dfu-only.toml). Before a diagnostic or OTA session,
restore the verified helper and configuration into their temporary runtime
directories:

```sh
./scripts/hr-study/prepare-helper.sh
```

Preparation checks the cached binaries and copies them into `/tmp/elixir-itd`
with configuration under `/tmp/elixir-itd-config`. `ELIXIR_ITD_RUN_DIR`,
`ELIXIR_ITD_CONFIG_DIR`, and `ELIXIR_ITD_CACHE_DIR` select those locations from
the inherited environment or the ignored repository-root `.env.local`; the
process environment overrides that file. Clearing `/tmp` therefore requires
preparation again, not a rebuild. The cache survives until explicitly removed,
but its contents are disposable and rebuildable. Keep it ignored; keep retained
firmware and study data in their private `dev-share/pinetime/` directories
rather than inside the helper cache.

For a study, use `scripts/hr-study/record-prepared.sh`. That wrapper restores
the helper and holds a sleep inhibitor for the bounded recorder process.
Supply the paired watch address through `--address` or `ELIXIR_HR_ADDRESS`;
never put a real device address in tracked documentation or scripts. Follow
the [study instructions](../scripts/hr-study/README.md) for protocol matching
and capture limits.

The permitted inspection commands are:

```sh
itctl fw version
itctl get battery
itctl get heart
itctl get steps
itctl get motion
itctl watch heart --json
itctl watch steps --json
```

`itctl set time now` is safe when a time change is intended, but it changes
state. Do not use resource-loading, filesystem-write, notification, or weather
commands for ElixirTime maintenance.

For a desktop OTA, use only the temporary DFU-only ITD path—not the vendored
Python legacy controller. The latter uses an unreliable `gatttool` transport
and is retained only as upstream reference source, not as an ElixirTime tool.
The current known-good workflow is:

```sh
# On the watch first: Settings -> Over-the-air -> Firmware & files -> Enabled.
# Keep the watch seated securely on its charging dock for the entire transfer.
# Phone Bluetooth off; the PineTime is paired with this PC.

itd_run=/tmp/elixir-itd
itd_cfg=/tmp/elixir-itd-config
# Use the completed fresh external directory from scripts/elixir-build.sh.
: "${release_build:?Set release_build to the completed normal build directory}"
version="$(sed -nE 's/^project\(pinetime VERSION ([0-9]+\.[0-9]+\.[0-9]+).*/\1/p' CMakeLists.txt)"
archive="$release_build/release/pinetime-mcuboot-app-dfu-${version}.zip"

./scripts/hr-study/prepare-helper.sh

# In one terminal, foreground only; never enable a systemd service.
ELIXIR_DFU_ONLY=1 XDG_CONFIG_HOME="$itd_cfg" "$itd_run/itd"

# In a second terminal, first prove the live connection and package.
XDG_CONFIG_HOME="$itd_cfg" "$itd_run/itctl" --socket-path "$itd_run/itd.sock" firmware version
./scripts/elixir-release-verify.sh --profile normal "$archive"

# Send only the application ZIP. Do not interrupt the roughly nine-minute transfer.
XDG_CONFIG_HOME="$itd_cfg" "$itd_run/itctl" --socket-path "$itd_run/itd.sock" \
  firmware upgrade --archive "$archive"
```

The archive must contain only `manifest.json`, the application `.bin`, and
the application `.dat`; it must never contain a bootloader, recovery image, or
resources. When the client exits, the watch should reboot. Stop the temporary
daemon, start a fresh DFU-only daemon, and require `firmware version` to report
the new version. Then check Terminal face/core behaviour on the watch and
validate it from `Settings -> Firmware`. The fresh daemon is necessary because
DFU-only mode intentionally does not reconnect after the reboot.

## Building and maintaining

Initial repository setup:

```sh
git switch firmware/elixir-time
git fetch upstream --tags
git log --oneline --decorate -1
```

Build with the documented toolchain/container workflow in
[Build with Docker](buildWithDocker.md), then build both the application and
recovery artifacts. The CI workflow is configured for pushes and pull requests
targeting this branch. On a fork whose default branch does not yet contain the
workflow, validate locally first: GitHub will not expose that branch-only
workflow for manual dispatch. The LittleFS target disables debug logging
because the pinned LittleFS debug trace has more formatting arguments than the
nRF5 SDK logger; this affects diagnostics only, not file-system behaviour.

InfiniSim is deliberately not part of the ElixirTime release process. It
requires additional desktop dependencies and offers primarily interactive UI
testing; it does not test the HRS3300, BLE radio, bootloader, or OTA transport.
The mandatory release checks are the reproducible application/recovery builds
and the deterministic package verification described in
[`scripts/elixir-release-verify.sh`](../scripts/elixir-release-verify.sh).

To bring in a later upstream release, create a temporary maintenance branch,
merge or rebase onto the desired upstream tag, build both targets, inspect the
feature and settings changes, then merge the tested result back into
`firmware/elixir-time`. Keep ElixirTime-specific changes small, concentrated
in registries and clearly commented patches; do not edit generated files.

## Normal release candidate

The release preparation branch consolidates the corrected baseline and helper
maintenance onto the product ancestry. `main` remains an independent upstream
mirror. See [branches](branches.md) and the exact [upstream disposition
record](elixir-upstream.md) and [1.16.14 candidate notes](releases/elixirtime-1.16.14.md).
Multiple-alarm storage migration, compiler upgrades and extra watch faces are
deferred.

The normal build uses the baseline estimator with `ELIXIR_HR_STUDY=OFF`,
Release mode and the recorded GCC 10.3/SDK 15.3 toolchain. Use a fresh output
directory outside the source checkout so a previous study CMake cache cannot
affect the release:

```sh
release_build="$(mktemp -d /tmp/elixirtime-1.16.14-normal.XXXXXX)"
./scripts/elixir-build.sh --profile normal --build-dir "$release_build"
./scripts/elixir-release-verify.sh --profile normal \
  "$release_build/release/pinetime-mcuboot-app-dfu-1.16.14.zip"
bash tests/test-release.sh
```

For the private archive, keep normal and study profiles in separate
directories. Each profile holds `elixir-build-provenance.json`, an
`application/` directory with CMakeCache and application files, and a
`recovery-build/` directory. Select the exact candidate and pass both roles:

```sh
: "${candidate:?Set candidate to the exact private candidate directory}"
./scripts/elixir-release-verify.sh --profile normal \
  --artifacts-dir "$candidate/normal/application" \
  --recovery-artifacts-dir "$candidate/normal/recovery-build" \
  "$candidate/normal/application/pinetime-mcuboot-app-dfu-1.16.14.zip"
```

The build/verifier records source and submodule identities, explicit build
configuration, builder/tool identities and output hashes. The bundled MCUboot source remains
tracked; normal builds explicitly use the locked builder imgtool and compare
its output with the bundled implementation during candidate acceptance. Only the verified
application ZIP is eligible for OTA. Recovery is built and integrity-checked
but is not flashed. Keep application and recovery evidence separately in the
private candidate directory. A candidate record must distinguish built,
flashed, installed-version-confirmed, on-watch-validated and battery-accepted.

The completed comparison archive is at
`$HOME/Documents/dev-share/pinetime/study-sessions/archive/2026-11-28-hr-comparison/`.
It retains original JSONL filenames and contents, manual sidecars, an indexed
summary, a new checksum manifest and historical manifests. New bounded
sessions still write to `study-sessions/`. Raw observations and local logs
must not be committed or included in CI artifacts.

For a normal-wear trial, deliberately select the daily settings on the watch:
one-minute HR sampling, AOD off, medium brightness and a 15-second screen
timeout are the initial recommendation. Existing choices survive OTA,
including the study's 30-second interval; do not silently reset them. Factory
HR remains Off. Five-minute sampling can reduce sensor time but readings
remain unavailable after the existing two-minute expiry.

Record 24–48 hours of wear with actual battery percentages/times, companion
use, charging interruptions and unusual behavior. Compare similar usage and
charge ranges, reporting limitations. No battery improvement or acceptable
runtime is established by compilation or by a short HR study. Power-related
changes require a new identified candidate and affected validation.
