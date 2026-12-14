# Corne V23.4: 500 KiB release budget

The cumulative overlay selects the already ARM-compiled V23.2 direct
nice_view firmware and V23.2.1 publication correction. All production
firmware inputs are byte-identical to V23.2.1. The stock LVGL appearance
is not retained: the previously requested direct UI is selected for
substantial Flash headroom. No V23.1/V23.3 experimental storage changes
are activated.

Measured earlier V23.2 ARM build (logs_133130525573.zip): left Flash
456552 B, RAM 202348 B; right Flash 224924 B, RAM 57084 B.
Padded UF2 application payload 456704 B / 225024 B.
Left headroom: 54 KiB below 500 KiB, 94 KiB below 540 KiB.
These are previous build measurements, not newly linked results.

Only package_v23.py, its host tests and documentation are changed
relative to V23.2.1. Enforce the independent 512000-byte release
budget AFTER validation of the full binary and legacy UF2 limit.
The actual padded payload is measured, and no truncation or artificial
padding is allowed. Reports retain the linked ELF/map evidence and
include release_budget_bytes, release_budget_compatible, and
release_headroom_bytes. Oversize artifacts are not published.

18/18 host test suites pass. Actual direct Kconfig fixtures, exact
500 KiB boundary, oversized/stale/corrupt payloads and prior 540 KiB
guard are covered. No new complete ARM build or hardware test.
No manual source deletion, bootloader update, or Studio change.
