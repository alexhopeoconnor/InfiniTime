# ElixirTime 1.16.13 release candidate

This candidate prepares the corrected baseline estimator for ordinary use on
PineTime with the Terminal watch face. PPGv2 remains parked. It is based on
InfiniTime 1.16.1 with selected subsequent reliability fixes; see the exact
upstream disposition record.

Normal firmware uses Release mode and contains no private HR-study transport.
The retained core includes time, steps, alarm, timer, stopwatch, notifications,
HR settings, OTA and recovery controls. The candidate addresses navigation
history after timeout, timer display wake-lock release, notification preview
interference with alerts, file-service resource/error behavior and BLE
notification allocation/DFU behavior. Sleep gesture and AOD flash transitions
are reconciled with upstream. These statements describe source intent;
required device observations must be recorded before acceptance.

The HR estimator remains best-effort on HRS3300. Readings become stale and
expire after two minutes; normal firmware stores no HR history. Acquisition
is suspended while externally powered. Existing preferences survive OTA;
change the study's saved 30-second interval deliberately on the watch. The
initial daily-wear recommendation is one-minute HR, AOD off, medium brightness
and 15-second screen timeout. These are user choices, not a settings reset.

Multiple-alarm storage migration, compiler changes and extra watch faces are
deferred. No battery improvement or runtime guarantee is established by
source tests. A 24–48-hour wear trial with measured observations is required.

Install only the verified application DFU ZIP using the documented OTA
procedure, with current dock/exclusive-BLE/recovery checks. Keep the known-good
upstream application rollback package. Recovery/bootloader/resource outputs
are not part of this update. Validate on the watch only after core smoke
checks. Source, artifact hashes and actual acceptance state are recorded in
the private candidate evidence.
