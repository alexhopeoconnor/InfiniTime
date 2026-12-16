# ElixirTime agent guide

## Scope and priorities

The product branch is `firmware/elixir-time`, based on upstream InfiniTime
`1.16.1`. Prepare releases on an ordinary `maintenance/release-*` branch in
the existing checkout, then integrate only after device and battery acceptance.
Do not create or use Git worktrees without explicit user approval.
The current product priorities are, in order:

1. The visual design and usability of the Terminal watch face.
2. Honest, understandable heart-rate behaviour on the existing HRS3300
   hardware.
3. Regression-free core watch features: time, alarms/timer/stopwatch, steps,
   notifications, and OTA recovery.

Do not start a Home Assistant bridge, persistent desktop companion, new BLE
protocol, or broad feature restoration unless the user explicitly asks. The
existing background heart-rate scheduler is intentionally auto-armed whenever
the user selects an interval; preserve its distinction from a manual
foreground measurement. The watch has no independent network link; future
remote integrations belong primarily on the phone side.

The Terminal HR details view reads a synchronized RAM snapshot. Preserve
fresh-peak gating, scheduled three-analysis windows, unchanged-value age
refresh and changed-only standard HRS delivery. Study captures using this
policy must record their candidate provenance; see scripts/hr-study/README.md.

The user has explicitly authorised one narrow exception: temporary
`ELIXIR_HR_STUDY` comparison firmware may expose the private, unadvertised
Elixir HR Study GATT service. It is compiled out by default, captures one
20-byte acquisition-attempt summary at a time, and is only for a bounded Docker
recorder session with the phone Bluetooth off. A study record is retained until
the recorder has durably written JSONL and explicitly acknowledges its
sequence; BLE indication confirmation alone is never sufficient. Do not turn
it into a companion API, add it to advertising, replay cached data through the
standard Heart Rate Service, or ship it in normal ElixirTime builds.

`doc/elixir-time.md` is the product and maintenance guide. Keep its statements
in sync when an ElixirTime-specific design decision changes.

## Device and Bluetooth safety

- The supplied cable is power-only. It is not a USB data, serial, or debug
  connection.
- Do not take over the watch's BLE connection while the phone or another
  companion is active without the user's confirmation. Stop the temporary
  desktop client when its task ends so the phone can reconnect.
- Never change, delete, or reinterpret the persisted `Settings` structure just
  because an ElixirTime feature is unbuilt. It remains compatibility data.

## ITD and itctl: bounded desktop diagnostics and application DFU

`itd` is a Linux daemon and `itctl` is its Unix-socket CLI. `itctl` is **not**
a direct BLE client: `itd` must be running and retains the active watch
connection for its lifetime.

Do not install, enable, or autostart `itd` as a user service. In particular,
never run `systemctl --user enable itd` for this project. Run it manually for a
bounded diagnostic or application-DFU session, then stop it so the phone can
reconnect.

The upstream defaults are not read-only: they reconnect, set the watch time,
and send connection notifications. A diagnostic configuration must explicitly
turn off reconnection, connect/reconnect notifications, time setting, weather,
metrics, and FUSE:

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

The reviewed ITD build recipe lives in `scripts/itd/`: `source.lock` pins the
upstream revision and toolchain, and `elixir-dfu-only.patch` preserves the
local customization. Follow `scripts/itd/README.md` to build into the ignored
`.cache/itd/` directory. No sibling checkout is required. Run
`scripts/hr-study/prepare-helper.sh` to verify and restore those binaries and
the tracked configuration into `/tmp` after temporary files have been cleared.
Neither building nor preparation connects to the watch.

Always start the helper with `ELIXIR_DFU_ONLY=1`. This mode does not initialise
notification relay, music, calls, weather, metrics, PureMaps, FUSE, automatic
clock setting, or reconnect behaviour. It still exposes ITD's normal local
control API; it is not a restriction on which commands that API can execute.
Use only the permitted operations below, and do not substitute upstream ITD
defaults.

Use `scripts/hr-study/record-prepared.sh` for a study. It checks for an existing
recorder, restores the helper, and prevents sleep for the bounded session.
Supply the watch address with `--address` or `ELIXIR_HR_ADDRESS`; keep actual
device addresses and private study data out of tracked files. Machine-local
defaults belong in the ignored repository-root `.env.local`, copied from
`.env.example`: command-line options override the inherited environment, which
overrides that file. The file is literal `KEY=VALUE` data and is never
executed. Generated binaries, source, checksums, and provenance stay in the
disposable `.cache/itd/` cache. Private recordings default to
`$HOME/Documents/dev-share/pinetime/study-sessions/`, overridden with
`ELIXIR_HR_DATA_DIR`. Retained firmware archives belong under
`$HOME/Documents/dev-share/pinetime/firmware/`. Use the maintained source and
scripts in this repository; a baseline worktree, standalone recorder snapshot,
and sibling ITD checkout are not required. The old `scripts/hr-study/data/`
path remains ignored for legacy files but is no longer the recording default.
Create only the PineTime-specific directories with private permissions; never
change permissions of their shared `dev-share` parent.

After that configuration is reviewed and the user has authorised the BLE
session, these are the permitted diagnostic operations:

```sh
itctl fw version
itctl get battery
itctl get heart
itctl get steps
itctl get motion
itctl watch heart --json
itctl watch steps --json
```

`itctl set time now` changes the watch clock; use it only when explicitly
requested. The user has authorised `scripts/hr-study/record.sh` to perform one
such sync before a normal study session, unless its `--no-sync-time` flag is
used. It must first prove the connection with `itctl firmware version`, then
stop the temporary daemon before the Docker BLE recorder starts. Do not use
`itctl resources`, mutating `itctl filesystem` commands, `itctl notify`, or
weather-update commands.

## Approved desktop OTA update discipline

Use the vetted DFU-only `itd`/`itctl` path for normal, application-only desktop
OTA. Do not use the vendored Python legacy controller or a hand-modified copy
of it: its `gatttool` transport is not a reliable ElixirTime maintenance path
and can report a failed transfer poorly.

Before an OTA, all of the following are mandatory:

1. Build and validate both application and recovery targets. InfiniSim is not
   a required check: it is intentionally outside this project's toolchain.
2. Record and verify the SHA-256 of the exact application DFU archive.
3. Keep a known-good upstream application DFU archive available for rollback.
4. On the watch, enable `Settings -> Over-the-air -> Firmware & files`.
5. Physically verify that the watch is seated securely on its charging dock,
   then confirm sufficient battery, an exclusive BLE connection, and a
   recovery route. Do not begin or continue a desktop OTA while it is off the
   dock: movement can break the long BLE transfer.
6. Start the temporary daemon with `ELIXIR_DFU_ONLY=1`, using a temporary
   `XDG_CONFIG_HOME` and socket, then prove the connection with `itctl firmware
   version`. The desktop must be paired with the watch; a stale bond that
   immediately disconnects must be removed and paired again, never worked
   around with the legacy script.
7. Run `scripts/elixir-release-verify.sh`, then send exactly the verified
   application archive with `itctl --socket-path /tmp/elixir-itd/itd.sock
   firmware upgrade --archive <absolute-application-zip>`. Keep the client in
   the foreground until it exits. This uses 20-byte Legacy-DFU packets and can
   take about nine minutes; do not start another BLE client or interrupt it.
8. After the expected reboot/disconnect, stop the daemon. Start a fresh
   DFU-only daemon and require `itctl firmware version` to report the newly
   built version before treating the transfer as successful.
9. On the watch, open `Settings -> Firmware` and validate only after the
   Terminal face and core smoke checks succeed.

Never flash a bootloader, recovery image, resource package, or arbitrary
archive as part of normal ElixirTime iteration. Physical recovery requires SWD
pogo pins and a compatible programmer.

## Normal release preparation

Keep the corrected baseline estimator and the complete persisted settings
layout. PPGv2 remains on its research branch. Use `scripts/elixir-build.sh`
with an explicit `normal` profile and a fresh output directory, followed by
`scripts/elixir-release-verify.sh --profile normal` against the exact
application ZIP. Normal builds must be Release with study telemetry OFF.
Use the recorded builder/toolchain shared with CI; retain source, submodule,
configuration, tool and artifact identities. Build application and MCUboot
recovery targets explicitly, keeping recovery outputs separate. Never flash
recovery as part of this workflow. Run `bash tests/test-release.sh`.

Read `doc/elixir-upstream.md` for the reviewed upstream snapshot and excluded
features. Raw studies, manual counts, battery observations and device logs
remain private under `dev-share/pinetime`. Preserve historical manifests and
all raw data when archiving. Never alter the shared dev-share parent permissions.

A successful build is not device acceptance. Obtain current OTA prerequisites,
query the installed version afresh after transfer, and obtain explicit
on-watch firmware validation. Normal-wear battery acceptance requires real
24–48-hour observations. Settings survive OTA: never silently reset a saved
30-second interval or change the wearer’s selected daily-use settings. Public
pushes, tags and release publication require separate authorization.
