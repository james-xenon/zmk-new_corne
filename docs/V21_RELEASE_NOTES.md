# V21.1 — session monitor and CI correction (firmware candidate)

Apply to the current V20 `zmk-new_corne` from dddd.zip, or over the preceding V21 candidate from the same archive; not to a different revision. Keep a Git commit and working V20 UF2 files before updating. `zmk-ws2812-driver` is unchanged. No Settings Reset UF2 needed for normal upgrade. Flash both new halves only after all four GitHub Actions jobs pass; test first by USB.

## Implemented in source
- Additive versioned Custom RPC with capability discovery, live Hold-Tap parameters, reset to original compiled defaults, saved overrides. Original hold-tap decision logic retained, per-press snapshot avoids live mutation during a press. Source identity isolates overrides after configuration changes.
- Read-only compressed build-input snapshot for keymap/conf; no pretend writable filesystem. Static action inspection from these snapshots plus existing runtime RPCs.
- RGB preferences, all original effect IDs, hue/saturation/brightness/speed/widget brightness; central read-back, optional right relay. Original renderer and rail-management source unchanged except appended RPC adapter in isolated build checkout.
- Cached battery telemetry for both halves and age, reset reason, current activity and sleep timers.
- Monitor OFF by default on both halves. Studio can request a 15-second renewable session or explicit boot-local continuous mode; both pause in idle/sleep. Logical capture has its own renewable lease, counters and rapid/repeated logical-edge statistics, no background timer or flash logs.
- Volatile active host-link TX power control (0..+8 dBm); compiled +8/+4 defaults and split link unchanged.
- Expanded scoped reset: existing V21 controls plus DYA runtime macro/combo/tapdance, default layer and OS override. No broad settings wipe, no bond erase. Reports partial completion; split enqueue is not a peer ACK.

## Not implemented / not verified
This is not a final all-editable firmware. Static macro/combo/tapdance definitions remain compiled; existing dynamic entries are editable with their existing limits. Arbitrary text edits, layer-specific RGB colors/flashes, global mouse speed/acceleration, persistent both-half TX power, full right read-back/ACK, raw KSCAN diagnostics, stack usage, automatic watchdog recovery, BLE name reset and a fully transactional reset are not implemented. Studio 0.3.1 does not yet know this new protocol. No hardware, full ARM or real west-install execution performed in this environment. Do not infer complete stability or improved battery life.

Host verification for this candidate: V12, V14, V15, V17, V18.5, V20, V21 passed locally. The exact V16 final-linker-map check from the supplied failing CI log was reproduced and now passes, including rejection of a missing new V21 symbol. Full V13, V16 and V18 local runs hit time limits. V21 C tests compile the production Hold-Tap include, monitor and logical diagnostic source against minimal host stubs; 13,690 RGB wire round trips, seven zlib round trips, lease expiry/renewal, boot OFF, idle/sleep, continuous mode, and logical capture counters. These are not Zephyr concurrency/hardware tests. DYA scope reset and split delivery still require real ARM integration tests. GitHub Actions retains all ten host gates and full ARM builds. Check audit source changes, kconfig and map, and Flash/RAM usage. Test RGB, press/release, sleep, BLE and autonomy before retiring V20.

## Next app step
`docs/V21_RPC.md` specifies wire and reset semantics. Use capability discovery and errors, not assumptions. Move Subsystems and raw Custom Settings to Developer; present common settings as named controls, hide physical PMW3610 where not present. Keep static and runtime lists distinguishable. Display data unavailable and last update rather than invented values. Do not allow editing V21 settings on V20.

Version note: the Device Info version label remains `Corne V21` plus the actual configuration commit hash. V21.1 identifies this correction package.

## V21.2 — RPC logging compile correction
Incremental patch for V21.1, not standalone on V20.
GitHub Actions log logs_132749291631.zip: all host gates passed; right
and both settings-reset builds succeeded; left ARM compilation failed
in the response-buffer macro because __log_level was undeclared.
Added the logging header and LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL)
before the RPC macros, following the existing V17/V18 pattern.
The new source regression guard passed and rejects the previous source.
Full local V21 test rerun timed out; no full ARM rebuild or hardware
test has been performed for V21.2. No protocol, monitor policy,
power management or runtime logic changed. Previously documented
missing features remain outstanding.

## V21.3 — extended runtime controls (candidate)

Incremental over V21.2, whose successful ARM build was reported by the user. V21.3 adds compiled action enumeration and bounded persisted field overrides applied at restart, pointer movement/scroll scale and timings, colors/timing of existing widget indications, encrypted request-driven right-half readback, per-half sampled GPIO matrix diagnostics, saved host/split TX preferences with reconnect fallback policy, and two on-demand stack high-water marks. Reset mask expanded; old RPC protobuf and operation numbers retained. No new periodic diagnostic jobs; watchdog default remains OFF. No changes to canonical V20 keymap/config/power engine/driver repository. Deterministic source transformations are performed in the isolated dependency checkout. Both ordinary halves must be updated together; preserve settings-reset and V20 fallback UF2s. Do not flash mixed V21.2/V21.3 halves.

Limitations: compiled static action topology, arbitrary Press/Release and parameter-routing edits, insertion/deletion, arbitrary layer trigger redesign and arbitrary DTS/Kconfig text execution are not implemented. Static edits require restart, not firmware rebuild. Readback is an actual runtime snapshot, not a distributed atomic commit or confirmed flash write. Radio fallback, GATT integration, native behavior adapters and stack measurements require ARM and hardware validation. New radio functionality enables dynamic TX control on the right; default +8/+4 and original connection timing remain. No claim of unchanged physical current or fully verified firmware.

Host tests: test_v21_host.py and test_v21_3_host.py passed locally. V21.3 tests compile actual static journal, pointer, raw matrix and widget logic with host stubs and check source contracts. Other full regression suites were attempted together and exceeded the local time limit; they remain mandatory CI gates. No ARM toolchain or physical device here. Code/contract review is not a full integration test. See V21_RPC.md for details.


## V21.4 — feature freeze candidate (cumulative package)

Adds only the remaining practical display preferences: existing RGB/display inactivity timer enable and 1–60 minute duration, temporary indicator enable, explicit save/readback/compiled-default reset on both halves, and scoped reset of private BLE profile labels without touching any pairing keys. Adds op 29/30, capability bit 7, peer page 9 and reset scopes 65536/131072. Existing physical timer shortcuts retain V20 volatile semantics. Logical key counter reads now require an unlocked Studio. No new periodic work, diagnostics or changed sleep/rail algorithms. Static-editing topology limits remain intentional. V21.4 is the feature-freeze candidate: do not continue adding features before end-to-end testing.

Validated locally: V17 existing host suite including full real BLE RPC adapter with new label reset assertions; V21 host suite; V21.3 host suite; V21.4 new policy and reset C tests using minimal adapters. These tests cannot validate real GPIO, HCI/GATT, RTOS concurrency or ARM integration. GitHub Actions still requires every prior host suite and all four UF2 builds. No GitHub push, ARM build, or hardware test was performed. V21.3 and V21.4 require both ordinary halves to be updated together after successful builds. Preserve the V20 UF2s and the successful V21.2 commit as recovery points.

## V21.5 - final controls and recovery candidate

Cumulative patch for the supplied V20 repository, including V21.1-V21.4. Fixes the V21.4 left ARM failure from logs_132757962486.zip (`ZMK_KEYMAP_LEN` missing header in static records) and Nordic `RADIO_COUNT` macro collision. Adds matrix header also in combo adapter. No change to checked-in keymap, baseline activity, RGB engines, battery curve, power settings or dependency revisions. New bounded queue capacities, readback and guarded BLE latency, versioned records, explicit recoverable two-half restore, six-thumb physical emergency gesture. No new periodic diagnostic or gesture timer; extra reserved queue RAM and a dormant recovery worker stack. See V21_RPC.md for limits and UI contract. The gesture requests restore on release after >=5 seconds, not while held. No extra LED indication. The original actions of the six keys still execute, and the procedure is not a replacement for full factory reset.

Validation: V21 and V21.4 host suites and new V21.5 tests passed locally. V21.5 tests compile actual policy, queue and link code against minimal host adapters and test source integration anchors; they are not an ARM build, actual BLE negotiation or hardware verification. Short V17/V21.3 runs emitted passing individual checks but timed out before normal process completion. Other old host tests remain required in CI. ARM compile of this candidate, peer reset on hardware, physical gesture, new memory report and battery consumption remain unverified. No claim of production stability. Build all four UF2, preserve the V20 rollback files, and verify both halves and recovery before proceeding to the Studio implementation. Device Info retains the Corne V21 label plus the actual commit; this package is V21.5.
