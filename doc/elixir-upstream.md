# ElixirTime upstream reconciliation

Reviewed upstream snapshot: `840348c7541c78adbc996c905528debaf5d46669`, refreshed 2026-11-28. Local `main` mirrors this snapshot. Product ancestry was fast-forwarded from `cd4ef8d6` through maintenance `3b029bd5`; release preparation is `maintenance/release-1.16.14`. Research branches are preserved; PPGv2 is parked.

The upstream compare range diverges from the stable tag, so an already-covered change can appear here even when its equivalent is present in the 1.16.1-based source. Disposition is based on actual enabled code, not ancestry alone. This is a release-preparation record: source tests and hardware/battery evidence are separate gates.

| Exact commit | Change | Disposition | Rationale |
|---|---|---|---|
| [ad73e1b92b235e1e88c2a1a37c9970557bb56dd2](https://github.com/InfiniTimeOrg/InfiniTime/commit/ad73e1b92b235e1e88c2a1a37c9970557bb56dd2) | Update Intro.md (#2414) | Deferred | Upstream introductory documentation; no change to the normal watch build. |
| [f882df9544303247712829371831851d2ae5c5ef](https://github.com/InfiniTimeOrg/InfiniTime/commit/f882df9544303247712829371831851d2ae5c5ef) | Improve buildscript to allow for custom selection of apps/watchfaces (#2429) | Already covered | ElixirTime already has explicit app/service registries; normal/study profiles are handled by the release build entry point. |
| [6572b508d1aa73423ef05770f2ad4e76e4d90dde](https://github.com/InfiniTimeOrg/InfiniTime/commit/6572b508d1aa73423ef05770f2ad4e76e4d90dde) | Disable LowerWrist during sleep mode  (#2415) | Included | Respect sleep mode for LowerWrist; source applicability confirmed. |
| [8a9ccf21c9344f1df8752caf1ffea54a08bccaf0](https://github.com/InfiniTimeOrg/InfiniTime/commit/8a9ccf21c9344f1df8752caf1ffea54a08bccaf0) | Adjust display init sequence to fix a rotation issue on the new ST7789P3 display controller. | Already covered | The 1.16.1-based LCD initialization already has SleepOut after GateControl; no driver delta is required. |
| [b66c5de719c2d48c0f5a84fc39a61d61cf8d446e](https://github.com/InfiniTimeOrg/InfiniTime/commit/b66c5de719c2d48c0f5a84fc39a61d61cf8d446e) | Fix incorrect BLEFS documentation (#2442) | Deferred | BLEFS protocol documentation correction can be reconciled independently; firmware fixes are recorded below. |
| [71d1f5b45bd2bc9499acb16a5b6893f5aae0a15f](https://github.com/InfiniTimeOrg/InfiniTime/commit/71d1f5b45bd2bc9499acb16a5b6893f5aae0a15f) | Keep external flash awake during AOD | Included | Keep SPI flash awake while AOD may access it; preserve full-sleep power behavior. |
| [8d7a04e9d1a44041929d58c03b9eef2fba75b5cb](https://github.com/InfiniTimeOrg/InfiniTime/commit/8d7a04e9d1a44041929d58c03b9eef2fba75b5cb) | Clarify notification dismissal comment | Deferred | Comment-only clarification; alert/preview behavior is addressed with the functional changes below. |
| [bd5ceff215f8c23684fc1a7ade28430cf5591d49](https://github.com/InfiniTimeOrg/InfiniTime/commit/bd5ceff215f8c23684fc1a7ade28430cf5591d49) | Introduce AI policy based on CoMaps policy (#2472) | Deferred | Upstream contribution policy; no runtime behavior and no upstream submission planned. |
| [4f7b430c01667965cf49ea6467c187d3abb8c44e](https://github.com/InfiniTimeOrg/InfiniTime/commit/4f7b430c01667965cf49ea6467c187d3abb8c44e) | Update GCC (in doc and docker) to GCC15.3 | Deferred | Compiler/toolchain upgrade explicitly excluded; retain recorded GCC10.3/SDK15.3. |
| [5907b1235bdbe75dd554dc5a27534d77d1f9a909](https://github.com/InfiniTimeOrg/InfiniTime/commit/5907b1235bdbe75dd554dc5a27534d77d1f9a909) | Implement required stubs instead of linking nosys | Deferred | Newlib stub change accompanies compiler migration; do not mix toolchain changes into this candidate. |
| [825056574f47a8187b410b860f326050566553e2](https://github.com/InfiniTimeOrg/InfiniTime/commit/825056574f47a8187b410b860f326050566553e2) | Remove redundant LFS logging information | Already covered | ElixirTime disables the problematic LittleFS debug trace; release logging is disabled. Cosmetic log refactoring is unnecessary for this build. |
| [6c119eb52206b580b556b41633dddc1e1b66a8da](https://github.com/InfiniTimeOrg/InfiniTime/commit/6c119eb52206b580b556b41633dddc1e1b66a8da) | Antialias smaller system fonts (#2399) | Deferred | Font asset/rendering change needs visual and size review; Terminal design retained for this candidate. |
| [bbee39ea33d2a1f760e9164fac11844d758acc0d](https://github.com/InfiniTimeOrg/InfiniTime/commit/bbee39ea33d2a1f760e9164fac11844d758acc0d) | Add escaped quotes to LINK_FLAGS | Deferred | Broad linker flag quoting change; explicit controlled container paths and the focused recovery-map correction are used for this candidate. |
| [1eac3fbf226f9442a350b4a53b48ea47d71d91ba](https://github.com/InfiniTimeOrg/InfiniTime/commit/1eac3fbf226f9442a350b4a53b48ea47d71d91ba) | Improve notification preview UX (#2469) | Included | Notification preview lifecycle; evaluate together with active-alert protection. |
| [b0d40a2ddb417c7b6093e743b3f0620619096906](https://github.com/InfiniTimeOrg/InfiniTime/commit/b0d40a2ddb417c7b6093e743b3f0620619096906) | Refactor NotificationManager::Notification | Deferred | Broad notification-constructor refactor spans seven producers; existing alert/resource fixes can be integrated without this dependency. |
| [85afe767dab437d39fb5e348844c59144b396dc4](https://github.com/InfiniTimeOrg/InfiniTime/commit/85afe767dab437d39fb5e348844c59144b396dc4) | Watchface: Numerals (#2047) | Not applicable | Numerals face is unbuilt in the Terminal-only product. |
| [b02e59b3fdca525c49bc1043031d97a5b5f8f98a](https://github.com/InfiniTimeOrg/InfiniTime/commit/b02e59b3fdca525c49bc1043031d97a5b5f8f98a) | Remove Watchface Digital initialisation of variables no longer used (#2494) | Not applicable | Digital face is unbuilt. |
| [add77f9e4a8d364edbe7d8b44f0fdece222f3f84](https://github.com/InfiniTimeOrg/InfiniTime/commit/add77f9e4a8d364edbe7d8b44f0fdece222f3f84) | Add Legend watch face | Not applicable | Legend face is unbuilt. |
| [55812d501a2db876902e9bfd6347dd7e43308873](https://github.com/InfiniTimeOrg/InfiniTime/commit/55812d501a2db876902e9bfd6347dd7e43308873) | Fix outdated ITD link (#2455) | Already covered | Maintained helper docs already use git.elara.ws and the pinned source recipe. |
| [6a0cbc6d31df90776bd3e3818e75a4d48f02bdfd](https://github.com/InfiniTimeOrg/InfiniTime/commit/6a0cbc6d31df90776bd3e3818e75a4d48f02bdfd) | More pride watch faces (#2438) | Not applicable | Additional upstream faces are outside the Terminal-only product. |
| [9e69b86f0479723298416539e204ed71c0b01070](https://github.com/InfiniTimeOrg/InfiniTime/commit/9e69b86f0479723298416539e204ed71c0b01070) | Resets the appStack when the display is automatically moved back to the watch face | Included | Clear app history when returning automatically to Clock. |
| [2d1aa29c70e00a1a661eaa83c3829d8746e26cd1](https://github.com/InfiniTimeOrg/InfiniTime/commit/2d1aa29c70e00a1a661eaa83c3829d8746e26cd1) | Show selected watchface page first (#1872) | Not applicable | Watchface chooser is unbuilt; saved upstream selections safely fall back to Terminal. |
| [91a0a622c77b8aed80f1351f8190a02dbc84aac3](https://github.com/InfiniTimeOrg/InfiniTime/commit/91a0a622c77b8aed80f1351f8190a02dbc84aac3) | Implement DirtyValues on Tile, Quick Settings, Steps and Batt Info screens (#2471) | Deferred | Eight-file redraw refactor of occasional settings/info screens; Terminal already uses DirtyValues. Revisit with profiling if those screens dominate power use. |
| [0ffd888745aa14a67ad7cf9fb77ce45804e1d092](https://github.com/InfiniTimeOrg/InfiniTime/commit/0ffd888745aa14a67ad7cf9fb77ce45804e1d092) | Add Numerals and Legend to Watchfaces.md | Not applicable | Documentation for excluded faces. |
| [92fc20807811e7e7a72fa55f17e4713b5adb107c](https://github.com/InfiniTimeOrg/InfiniTime/commit/92fc20807811e7e7a72fa55f17e4713b5adb107c) | Legend description in Watchfaces.md | Not applicable | Legend documentation. |
| [c2b14fae2bf1c1a5007d79672d261c2a63883daf](https://github.com/InfiniTimeOrg/InfiniTime/commit/c2b14fae2bf1c1a5007d79672d261c2a63883daf) | FSService: Initialise WriteResponse::status on all paths (#2500) | Included | Initialize file-write status on every response path. |
| [fdd88830e19f82fa15742eed6bd3d57fcec3f65f](https://github.com/InfiniTimeOrg/InfiniTime/commit/fdd88830e19f82fa15742eed6bd3d57fcec3f65f) | Switch dice RNG | Not applicable | Dice is unbuilt. |
| [9ad16304f5fd526b781a760cf1313813d232645e](https://github.com/InfiniTimeOrg/InfiniTime/commit/9ad16304f5fd526b781a760cf1313813d232645e) | Fix DateTime::SetTime logging before initialized (#2396) | Deferred | Construction-time log correction affects logging-enabled builds; normal release logging remains disabled. Revisit with dedicated debug build. |
| [5f2d5668818399d622900d85e954008a41ea5e22](https://github.com/InfiniTimeOrg/InfiniTime/commit/5f2d5668818399d622900d85e954008a41ea5e22) | alarm: Add support for multiple alarms | Deferred | Four-alarm feature migrates /.system/alarm.dat v1 to v2; needs explicit forward/rollback migration acceptance. |
| [840348c7541c78adbc996c905528debaf5d46669](https://github.com/InfiniTimeOrg/InfiniTime/commit/840348c7541c78adbc996c905528debaf5d46669) | ci: fix clang-format failing | Included | Pin format job to ubuntu24.04; include product-branch PRs. CI execution requires a separately authorized push. |

## Open PR adaptations

The following open PR heads were reviewed and adapted. Their source intent
and bounded host regressions are distinct from hardware acceptance. An open
PR is not assumed accepted upstream.

| PR | Exact reviewed head | Attribution | Local adaptation |
|---|---|---|---|
| [2464](https://github.com/InfiniTimeOrg/InfiniTime/pull/2464) | `7e2d4875460ea51490b91e094a94938262005d4e` | SteveAmor / Steveis | Release timer screen wake lock on early expired-timer reset. |
| [2484](https://github.com/InfiniTimeOrg/InfiniTime/pull/2484), draft | `399396e821f8cb93ec307f5446f2fcee2c86882a` | DustinHab / Dustin | Query real alert controllers and skip only the automatic preview while an alarm/timer alerts; stored notifications remain readable. |
| [2506](https://github.com/InfiniTimeOrg/InfiniTime/pull/2506) | `c0d7ce99852493f5b19f9f5be4f4462dc919563e` | liamcharger / Liam Willey | Regular-file/open errors and unconditional directory close, on top of the merged response-status correction. |
| [2507](https://github.com/InfiniTimeOrg/InfiniTime/pull/2507) | `0cc5a936f9ea2bd6c0858b947a92df6640a4e927` | liamcharger / Liam Willey | Suppress HR/motion notifications during DFU, validate connection before allocating, handle allocation failure, update the single Nimble wiring site. |

Merged adaptations retain attribution to SteveAmor (navigation and preview
UX), Dāvis Mošenkovs (FS response initialization), kieranc (LowerWrist) and
mark9064 (AOD flash). The preview UX change is the explicit lifecycle
dependency for the local alert-preview guard. No notification-constructor,
settings-schema or service-registry refactor is required.

Host tests compile the production FS handler, HR/motion service logic, timer
screen/controller/wake-lock and notification preview transitions against
bounded fakes. Existing PPG/task/controller tests cover unchanged HR
invariants. Direct DisplayApp dispatch/history reset, actual display sleep,
AOD current, LowerWrist gestures and phone/BLE operation still require
device acceptance; a header truth table or successful compile is insufficient.

The draft state of #2484 does not substitute for behavior review; the local
change is judged by its controller interaction, stored-notification behavior
and actual alert acceptance. All four PR heads may change upstream.

The local FS follow-up retains signed seek/read results until checked. A
non-negative `FileSeek` result is a successful absolute offset; negative
seek/read errors produce a zero-length error response and close only an
opened handle. These changes are local additions beyond #2506. Production
handler regressions inject negative errors and exercise nonzero offsets.
Directory listings terminate on negative read/rewind errors and close once.
READ/WRITE reject path lengths that leave no terminator space while balancing
the transfer Start/Stop messages; rejected paths must not hold a wake lock. The
unreferenced `prepareReadDataResp` helper is hardened consistently but is not
claimed as test-exercised.

No causal attribution is made between the BLE resource fix and historical study disconnections. Source regressions establish bounded code behavior; alert interruption, actual sleep, optical acquisition, phone reconnection and battery use require physical-device observations.

## Parked estimator research

Upstream [PPGv2 PR2371](https://github.com/InfiniTimeOrg/InfiniTime/pull/2371)
remains open at reviewed head `568e791a15bc8afecd40ec8182679204e9aec96f`
(updated 2026-08-20, refreshed 2026-11-28). The `research/ppgv2` branch is
preserved unchanged; no estimator changes are included in this candidate.

## Release boundaries

Retain the corrected baseline estimator, bounded scheduled acquisition, dock suspension, live-only standard HR data, two-minute expiry and persisted Settings layout. Keep telemetry behind an explicit study profile. Do not add additional watch faces, migrate alarm storage, upgrade the compiler, or install a persistent desktop companion in this candidate.

The 1.16.14 candidate preserves the baseline FFT, thresholds and averages.
Its fresh-peak metadata, scheduled window and Terminal reading details are
local changes. The overlapping analyses share raw samples.
