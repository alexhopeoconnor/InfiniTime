# ElixirTime 1.16.14 release candidate

This candidate changes when a baseline HR estimate is published, while
preserving the FFT, quality thresholds and averaging mathematics. PPGv2
remains parked. The persisted Settings layout and selected interval survive
an application update.

Scheduled readings require three consecutive fresh accepted analyses within
two seconds, under the existing 30-second attempt deadline. The newest
baseline BPM is published only after that window completes. Rejected peaks,
partial attempts and sensor failures cannot renew an older reading. Live
continues sampling and publishes each fresh baseline result. Equal readings
refresh the watch's age but retain changed-value-only HRS notifications.
Changing between legacy foreground and background measurement also starts a
fresh attempt, so sleeping after a manual request cannot reuse its deadline.

Tap the Terminal HR row to inspect Latest, Window and History. Window displays
the median, range, span and age of three overlapping outputs. Up to eight
completed windows are retained in RAM, with Live history limited to one entry
per 30 seconds. History is not sent to the phone or written to flash. The
read-only screen preserves ordinary back/sleep behavior and changes no HR
settings. The old foreground HR app remains excluded, as does the new details
screen from recovery.

Normal firmware excludes study telemetry. Separate study builds keep the
20-byte protocol and durable sequence acknowledgement, with provenance
identifying the `baseline-fresh3-v1` acquisition policy. Scheduled study
acceptance represents a completed window; Live reports the first fresh
estimate of an attempt. Do not pool these results with historical
first-estimate studies. The recorder rolls back failed row writes before
retrying and stops on failed rollback, retaining the unacknowledged record on
the watch. Study summaries handle the 32-bit watch tick wrapping.

Host regressions cover fresh-peak metadata, acquisition deadlines and
transitions, publication/history isolation, snapshots, tick rollover, LVGL
lifecycle, release-profile exclusions and recorder durability. Pinned normal
and study application/recovery builds and their exact verification results
belong in the private candidate archive. Source tests and builds do not prove
accuracy, responsiveness, hardware usability or battery life.

Before installation, obtain current secure-dock, battery, OTA-enable and
exclusive-BLE prerequisites. Install only the verified normal application ZIP
through the temporary DFU-only helper and preserve the upstream rollback
application. Device smoke checks, explicit on-watch validation, Gadgetbridge
receipt, aligned reference comparisons and real 24–48-hour off-dock battery
observations remain separate acceptance gates. Keep this candidate on its
maintenance branch until the required device and battery acceptance.
