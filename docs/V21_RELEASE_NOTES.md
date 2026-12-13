# V21 — first firmware candidate for local Corne Studio control

Apply to the current V20 `zmk-new_corne` from dddd.zip; not to a different revision. Keep a Git commit and working V20 UF2 files before updating. `zmk-ws2812-driver` is unchanged. No Settings Reset UF2 needed for normal upgrade. Flash both new halves only after all four GitHub Actions jobs pass; test first by USB.

## Implemented in source
- Additive versioned Custom RPC with capability discovery, live Hold-Tap parameters, reset to original compiled defaults, saved overrides. Original hold-tap decision logic retained, per-press snapshot avoids live mutation during a press. Source identity isolates overrides after configuration changes.
- Read-only compressed build-input snapshot for keymap/conf; no pretend writable filesystem. Static action inspection from these snapshots plus existing runtime RPCs.
- RGB preferences, all original effect IDs, hue/saturation/brightness/speed/widget brightness; central read-back, optional right relay. Original renderer and rail-management source unchanged except appended RPC adapter in isolated build checkout.
- Cached battery telemetry for both halves and age, reset reason, current activity and sleep timers.
- Active-only software workqueue monitor, RAM counters; no hardware watchdog or auto-reboot. Logical key press/release capture on request, no flash diagnostics.
- Volatile active host-link TX power control (0..+8 dBm); compiled +8/+4 defaults and split link unchanged.
- Scoped reset command for new controls, keymap, encoder, timers. Full user reset requires invoking additional existing DYA operations in Studio (see RPC document). No bond erase.

## Not implemented / not verified
This is not a final all-editable firmware. Static macro/combo/tapdance definitions remain compiled; existing dynamic entries are editable with their existing limits. Arbitrary text edits, layer-specific RGB colors/flashes, global mouse speed/acceleration, persistent both-half TX power, full right read-back/ACK, raw KSCAN diagnostics, automatic watchdog recovery and a fully transactional reset are not implemented. Studio 0.3.1 does not yet know this new protocol. No hardware, full ARM or real west-install execution performed in this environment. Do not infer complete stability or improved battery life.

Host verification: new V21 tests compiled the production Hold-Tap include against minimal host stubs and checked save/reset/storage failure/sleep/in-flight behavior; 13,690 RGB wire round trips; seven zlib round trips; four original build jobs retained; strict anchor failure. V12–V15 host suites passed. Local attempts of V16–V20 did not complete within time limits; no pass claim for them. GitHub Actions retains all ten test gates and full ARM builds. Check audit source changes, kconfig and map, and Flash/RAM usage. Test RGB, press/release, sleep, BLE and autonomy before retiring V20.

## Next app step
`docs/V21_RPC.md` specifies wire and reset semantics. Use capability discovery and errors, not assumptions. Move Subsystems and raw Custom Settings to Developer; present common settings as named controls, hide physical PMW3610 where not present. Keep static and runtime lists distinguishable. Display data unavailable and last update rather than invented values. Do not allow editing V21 settings on V20.
