# V24 audit — confirmed independent flash settings and explicit factory reset

Exact base: user archive, eaa93ae192aca515c7057425064863c7e2ea1924.
The previous persistent corne_factory_safe/state pending marker was
restored at normal boot, matching the user's flags=1 screenshot.
The old split behavior queue could discard reports and used unacknowledged
GATT writes. A particular physical packet loss is not established.

Retain existing Studio RPC revision 48, profile records, NVS schemas and
readback pages. Append private encrypted read/write characteristic page 59.
Canonical fixed 20-byte command fits ATT MTU 23. Full-record validation,
Write Response acceptance, no NVS operations in RX. Central dedicated
3072-byte control worker isolates stack depth from Studio RPC. Separate
internal read params avoid stealing ordinary Studio tickets. Cancel expired
readback requests only via the pinned Zephyr GATT API and retain parameter
ownership until the callback. Ordinary split key queues remain unchanged.

Factory recovery is explicit and RAM-only. Recognize/ignore obsolete marker
at normal settings load; no auto erase, resume or write on boot. Validate
exact NVS region on both sides; right prepare expires after 20 seconds.
GO accepted once for prepared ID; right schedules erase before ACK and waits
5 seconds to allow the response. Central erases only after confirmed GO
response. On any failure central clears pending and reports the error.
Actual erases use existing guarded nvs_clear and cold reboot. This is NOT a
distributed atomic commit: power/radio failure at GO can leave one half
cleared; the independent settings_reset images remain fallback.
Full reset includes BLE bonds; the old Studio help text is misleading.

Independent profile resets restore compiled values even with modified
legacy fallback, NVS save result is visible on right page 61+2*i, disabled
reminder avoids periodic work, explicit policy change reschedules its
deadline. All other settings and source identity unchanged. Existing
500 KiB padded UF2 release gate remains mandatory.

Pinned source references verified:
https://github.com/zmkfirmware/zephyr/blob/v3.5.0%2Bzmk-fixes/subsys/settings/src/settings_nvs.c
https://github.com/zmkfirmware/zephyr/blob/v3.5.0%2Bzmk-fixes/subsys/bluetooth/host/gatt.c
https://github.com/zmkfirmware/zephyr/blob/v3.5.0%2Bzmk-fixes/subsys/settings/src/settings.c

19/19 host suites pass, including actual C wire, reset, profile, client
and server functions compiled against host adapters. No new ARM link or
hardware validation. Both halves must run the new firmware; old versions
do not support the private confirmed-control characteristic. No deletion.
