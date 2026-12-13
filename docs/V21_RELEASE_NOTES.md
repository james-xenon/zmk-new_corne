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
