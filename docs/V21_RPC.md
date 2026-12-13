# Corne V21 candidate — local Studio protocol, revision 1

Discovery: `corne__v21` through the existing DYA Custom RPC directory. Never hardcode its numeric subsystem index. The `.proto` and `.options` in `dya/v21` are the source of truth. This interface is additive: the existing Fast Keymap, settings, encoder, BLE management and DYA runtime protocols remain available. Request protocol=1 except capabilities (op 0). Status is signed errno (0 = success). Read operations 2 and 3 and all mutation operations require unlocked Studio. Mutations additionally require an active, non-sleeping keyboard. Reject unknown protocol/opcodes. Do not infer a hardware capability from a display label.

## Operations

| op | Request | Response |
|---|---|---|
| 0 | no arguments | values: Hold-Tap count, compressed source file count, RGB effect count (37 IDs 0–36), compiled left and right TX dBm, reset bitmask, software monitor mode (1 = monitoring, not reboot), host TX control capability |
| 1 | no arguments | values: left cached SOC %, right last BAS %, right BAS age ms, split connected, raw reset reason, activity enum, central monitor incidents, monitor running, central idle ms, central sleep ms. -1 indicates unavailable SOC/age. Right SOC is the reported BLE Battery Service value, not a new ADC reading. Do not present unknown as 0%. |
| 2 | index=source index, offset=byte offset | name, total=compressed bytes, offset, data up to 128 bytes; request sequential pages until total; decompress each file with zlib. It is a build-input snapshot, NOT writable device storage. No device IDs, bonds or current user settings are added to the snapshot. User-written keymap text itself may contain private macro strings. |
| 3 | index=Hold-Tap index, offset=0 current or 1 compiled defaults | name=device name, total=count, offset=ZMK behavior local ID (not index), values=[tap,quick,idle,flavor,flags,maskLo,maskHi], data=hold behavior NUL tap behavior NUL (UTF-8) |
| 4 | index=Hold-Tap index; values=full 7-element record | same as op 3 current after successful persistent write |
| 5 | index=Hold-Tap index | same as op 3 after successful removal of override |
| 6 | no arguments | central RGB preference values (7), see below |
| 7 | index=0 central only, 1 central plus queued right absolute update; 7 RGB values | central read-back. A nonzero status may mean central applied but right enqueue failed, or persistence failed. No remote applied/flash ACK exists. Re-read central on errors. |
| 8 | index=reset bitmask | values[0]=completed central scopes bitmask even if status is an error; split queue acceptance only. Not an atomic operation. |
| 9 | index=0 stop, 1 start, 2 stop and clear logical key counters | status |
| 10 | index=logical position 0..63 | values=[presses,releases,captureActive]; RAM only, logical events after scanning, not a raw electrical debounce trace |
| 11 | no arguments | values[0]=current active host-link TX dBm from controller; -ENOTCONN if no active profile connected |
| 12 | values=[requested host TX dBm], allowed 0..compiled left default | values[0]=controller-selected actual dBm; connection-local only, not persistent. No changes to right link/advertising/scan/latency. Reset or disconnect restores default. Use USB during first tests. |

Hold-Tap record: tap 1–5000 ms; quick and idle -1..5000 ms (the stock interpretation is retained); flavor enum 0 hold-preferred, 1 balanced, 2 tap-preferred, 3 tap-unless-interrupted. Flags bits 1 retro-tap, 2 hold-while-undecided, 4 linger, 8 hold-trigger-on-release. Linger requires bit 2; retro and undecided may not coexist in this implementation. Positions bitmap little word first; treat signed protobuf sint32 as unsigned bit pattern. Restrict UI selection to actual key positions. The Hold/Tap behavior references themselves are read-only, and the per-key binding parameters are still edited using Fast Keymap. Changing one shared definition affects every key that uses it. Existing press retains its copied configuration until released. Identity of compiled sources + revision + shield geometry namespaces the override records; changing that identity returns defaults. Keep exports for intentional migrations.

RGB record: [on=0/1, effect=0..36, hue=0..360, saturation=0..100, brightness=0..100, animation speed=1..5, widget brightness=10..100]. Send explicit Apply rather than live slider flood. IDs retain the V20 meaning. RGB engine retains the existing rail mutex, state layout, rendering and settings keys. The right update uses existing split command transport, saved through existing debounced path; right does not return its own RGB preferences. Do not show right read-back as confirmed. Layer colors, flashes and other compile-time RGB details not exposed by this interface.

## Reset policy

Mask bit 1 Hold-Tap overrides; 2 encoder overrides; 4 RGB + widget brightness defaults on central and queued to right; 8 idle/sleep defaults (requires connected right, queue only); 16 ZMK stored keymap/layer settings; 32 active host power. Mask 63 resets all these scopes. `status=0` means local operations and required enqueue succeeded, **not** a verified transaction across both halves. If partial, use completed mask and refresh. Confirm before destructive changes; no automatic retry of destructive calls. This is not a complete factory reset. The future Studio button must also reset existing DYA runtime macro slots (`reset_macro` with persist), runtime combos (`reset_combo`, save), runtime tapdance entries (`delete`, save as required by contract), and Custom Settings (`reset_settings` scoped to user settings), and restore BLE names/default layers using their existing APIs. Do not erase bonds, split identity or calibration. Factory reset remains a separate Settings Reset UF2 operation. Check each result and read back, report any unreset scope. Do not present a one-button success before all supported scopes complete.

## Source viewer

The firmware carries seven zlib streams: original keymap/config, two shield confs, Studio flags, effective keymap/config as passed into west after previous installers. These are exact input snapshots, not a dump of current keymap/runtime settings. Use Fast Keymap and Runtime subsystem data to overlay actual current bindings. Static macros, combos, tapdance and other definitions can be parsed from snapshot; do not claim live decoded DTS properties are available for all of them. Arbitrary text editing must export files for a rebuild. Do not accept arbitrary C/DTS edits via RPC.

## Diagnostics and power

The bundled software monitor checks system workqueue progress every 2 seconds in ACTIVE state, records incidents after an 8-second pending interval, stops in idle/sleep. No NRF WDT hardware, automatic reset, persistent logs, DYA watchdog protocol, or complete CPU lockup detection. Count is central boot-local. Both halves contain monitor; only central is reported by this RPC. This implementation adds some wakeups during active use, not a claimed energy improvement. The electrical KSCAN module and raw switch-bounce telemetry are NOT included; logical counters only. Record/export logs on PC. BAT data reuses existing central SOC and right BAS traffic without polling. PMW3610 absent. Existing pointing and mouse behaviors preserved; global editable acceleration/scaling not added. No new periodic BLE requests.
