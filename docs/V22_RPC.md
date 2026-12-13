# Corne V22 additive RPC contract

Subsystem `corne__v21`, protobuf protocol=1 and existing 0–39 operations
remain. Operation 39 reports revision 48. Operation 48 reports
[revision, slot_count, target_count, profile_count, profile_fields,
factory_reset_schema, resource_page_count] = [48,32,N,7,7,2,5].
Ops 40+ require an unlocked Studio session; firmware retains the previous
activity/sleep/write guards. All numerical values are signed int32 unless
otherwise documented. No automatic repeated writes.

## Factory reset
RPC 36, or RPC 8 with index 262143, starts full destructive reset; 37 status,
38 resume pending. Response/status: [id, flags, last_errno, running, schema].
Schema 2. Flags: PENDING=1, RIGHT_PREPARED=2, LEFT_ARMED=4, DONE_ARMED=8,
ERASE_ARMED=16. The right-hand marker means the partition was validated,
not that flash was erased. This revision performs the erase only in the
explicit reset worker, serialized with settings writers; neither ordinary
boot nor a split disconnect executes an erase. Old V22 recovery records
are ignored. If delivery/erasure fails, the distributed reset can remain
incomplete; the original Settings Reset UF2 procedure remains the fallback.
Resume explicitly using op38 or the physical chord where a transaction
remains pending.
Warn explicitly that bonds are cleared and transport will disconnect.
A physical chord requires both halves linked and all six thumbs only.
Do not enable retry loops in Studio after the reset-induced disconnect.

## Resources — op 40
index 0: [total_RAM_bytes, linker_RAM_reserved_bytes,
app_code_partition_bytes, linked_application_flash_bytes].
index 1: [uptime_seconds, storage_partition_bytes,
configured_kernel_heap_reservation_bytes, reserved].
index 2: offset 1 starts/requests NVS scan; offset 0 polls cached result:
[errno, raw_NVS_sector_capacity_bytes, NVS_reclaimable_free_bytes, sample_uptime_s].
-EINPROGRESS is a pending scan; -EAGAIN means not sampled. Capacity includes
backend overhead; capacity minus reclaimable space is NOT exact live user
payload size. No writes are performed to collect this data.
index 3: [allocated_bytes, free_bytes, sum_of_per_heap_peaks_bytes,
registered_heap_count]. Only registered Zephyr k_heap pools, not all RAM,
libc heaps or arbitrary static buffers. -1/no heaps means unavailable.
Sum of independent peaks is not a simultaneous global peak.
index 4: offset 0 read/renew CPU measurement, offset 1 stop.
[errno, busy_permille, sample_interval_ms, lease_active]. First reading
returns -EAGAIN; sample again after >=100 ms, preferably around 1 s.
A 15 s lease expires automatically when supported. The boot-safe build
disables scheduler and heap runtime instrumentation: CPU returns -ENOTSUP
and heap returns [-1,-1,-1,0]. RAM, Flash, uptime, NVS and existing stack/queue
pages remain available. NVS scans are serialized with the settings backend.
Do not poll while disconnected.
Right equivalents through op22/23 peer read pages:
51 memory, 52 uptime, 53 heaps, 54 NVS start, 55 cached NVS,
56 CPU start/read/renew, 57 CPU stop. Existing stack and queue pages intact.

## Independent Hold-Tap

Use the native ZMK settings-table behavior ID allocator; no custom
reserved-ID patch. Always use the ID returned by op41. Existing persisted
IDs are retained by ZMK; fresh settings may allocate different IDs.
41(index=slot 0..31) reads values
[allocated, hold_target_index, tap_target_index, tapping_term_ms,
quick_tap_ms, require_prior_idle_ms, flavor, flags, positions_low,positions_high].
Response name = native device ID string, offset = ZMK local behavior ID,
data = ASCII user label, total=32. Empty slots use no-op native children.
42(index=slot) writes exactly 15 values:
[hold_target_index,tap_target_index, seven existing Hold-Tap timing/options
words in the same order as op4, six 32-bit words containing label bytes
little-endian, zero padded]. Label 1..24 characters, ASCII letters, digits,
space, dash, underscore, period only. Copy = read then write another slot.
Use op44(index=target) to enumerate supported targets dynamically:
response.name = actual device name, offset = local behavior ID, total=count.
The two actual child parameters remain the normal binding param1/param2.
Refresh metadata and behavior catalog after an edit. New target indices
must come from this firmware, not cached arbitrary behavior IDs.
43(index=slot) clears an unused slot; -EBUSY if directly assigned to keymap.
An indirect caller of a cleared slot resolves to no-op. Scope reset of
legacy Hold-Tap resets timings, not the allocation/name of independent slots.

## Flash profiles
45(index=0..6,offset=0 current or 1 compiled default) returns 7 values.
46(index=profile,offset=0 local / 1 both / 2 right) writes 7 values, or
zero values to remove the override. Queue acceptance for right is not
persistence success. Read peer and compare. Profiles 0..5: automatic layer
on, automatic layer off, manual1, manual2, critical battery, reminder.
Record [RGB24,fade_in_ms,hold_ms,fade_out_ms,gap_ms,repeat,enabled].
Each duration 0..2000, repeat 1..8, total conservative time <=16000ms.
Profile6 battery policy:
[warning_enabled,critical_threshold_percent(1..30),reminder_enabled,
reminder_interval_ms(30000..3600000),0,0,0].
Right peer pages 60+2*profile and 61+2*profile give first four and remaining
three fields; the last word of the second page is the last remote status.
An incomplete or wrong-token staged transfer cannot publish a partial record.
For each explicit write, compare the complete expected readback and status;
a status without matching record is not proof. Serialize profile updates.

## RGB
Existing op7 index0 left, index1 both, added index2 right only; payload
unchanged. Existing physical activity snapshots can synchronize on/off to
the central side. Use index1 or op47 to explicitly restore matching RGB
preferences. Op47 reads central record then sends it to right.
Peer page58: [completed_generation,last_errno,running,reserved].
Read before issuing a write, then wait for generation change and running=0,
verify error=0 and all seven preferences on pages1 and2. Return busy or
timeout explicitly, never claim physical phase/color equality from settings
readback alone.

## Suggested hardware checks
1. CI four UF2 jobs pass. Compare linker RAM/Flash with previous build.
2. Flash the two normal V22 halves first, without erasing settings. Test
   typing over USB and Bluetooth discovery, then both halves, layers,
   macros, sleep/wake and battery. This revision preserves the original nice!view display and does not
   enable startup battery indication. If a clean pairing is required,
   use the standard settings-reset UF2 on both halves, then normal UF2s.
3. Use new Studio to allocate two Hold-Tap slots with different timings,
   assign and exercise them; reboot and reread.
4. Change flash profiles independently, check both halves, reboot and reread.
5. Change RGB effect, color and speed on both; verify right generation and
   all preferences. Check ordinary RGB keys, reconnect, idle/wake.
6. Check RAM/Flash/NVS/stack/queue diagnostics. CPU/heap runtime counters are disabled in this revision.
7. Create intentional different RGB and keymap settings and at least one
   BT host bond. Test full reset from Studio and separately from six thumbs.
   Verify both halves restored, no old host bond works, new pairing works.
8. Compare deep-sleep/idle current and active scan responsiveness to V21.5.
