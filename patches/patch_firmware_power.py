#!/usr/bin/env python3
"""Apply narrow low-power fixes to this Corne's pinned ZMK/Zephyr modules.

Targets:
  1) Zephyr v3.5.0+zmk-fixes SAADC STOP/disable sequence, including clearing
     the pending IRQ through nrfx_glue.
  2) The manifest-pinned hal_nordic nrfx_spim.c Anomaly 195 workaround
     after every SPIM3 disable.
  3) james-xenon/zmk-ws2812-driver: power the WS2812 rail down while the
     widget's idle display is blank, restore the rail before wake redraw, and
     turn the rail off after boot when neither underglow nor static widget
     lighting needs it.

The script is fail-closed and idempotent. It validates all source anchors before
writing any file, creates byte-for-byte backups, and installs the complete V5 widget only over the verified pinned source.
"""
from __future__ import annotations

import argparse
import hashlib
import os
import stat
import tempfile
from dataclasses import dataclass
from pathlib import Path


SAADC_PATCH_MARKER = b"ZMK_SAADC_LOW_POWER_STOP_SEQUENCE_V1"
SAADC_IRQ_MARKER = b"ZMK_SAADC_IRQ_PENDING_CLEAR_V2"
SAADC_INCLUDE_ANCHOR = b"#include <zephyr/irq.h>\n"
SAADC_GLUE_INCLUDE = b"#include <nrfx_glue.h>\n"
SAADC_STOP_ANCHOR = (
    b"\t\tnrf_saadc_task_trigger(NRF_SAADC, NRF_SAADC_TASK_STOP);\n"
    b"\t\tnrf_saadc_disable(NRF_SAADC);"
)
SAADC_OLD_IRQ_CLEAR = b"irq_clear_pending(DT_INST_IRQN(0));"
SAADC_NEW_IRQ_CLEAR = b"NRFX_IRQ_PENDING_CLEAR(DT_INST_IRQN(0));"

SPIM_PATCH_MARKER = b"ZMK_SPIM3_ANOMALY_195_AFTER_EACH_DISABLE_V1"

WIDGET_PATCH_MARKER = b"ZMK_WS2812_IDLE_EXT_POWER_PATCH_V5"
WIDGET_OLD_PATCH_MARKERS = (
    b"ZMK_WS2812_IDLE_EXT_POWER_PATCH_V1",
    b"ZMK_WS2812_IDLE_EXT_POWER_PATCH_V2",
    b"ZMK_WS2812_IDLE_EXT_POWER_PATCH_V3",
    b"ZMK_WS2812_IDLE_EXT_POWER_PATCH_V4",
)


@dataclass
class Change:
    path: Path
    original: bytes
    updated: bytes
    marker: bytes


def _require_once(source: bytes, anchor: bytes, path: Path, description: str) -> None:
    count = source.count(anchor)
    if count != 1:
        raise RuntimeError(
            f"{path}: expected exactly one {description} anchor, found {count}"
        )


def _patch_saadc(path: Path) -> Change:
    if not path.is_file():
        raise RuntimeError(f"file not found: {path}")

    original = path.read_bytes()
    updated = original

    if SAADC_PATCH_MARKER in updated:
        if SAADC_OLD_IRQ_CLEAR in updated:
            if updated.count(SAADC_OLD_IRQ_CLEAR) != 1:
                raise RuntimeError(
                    f"{path}: expected one legacy irq_clear_pending() call"
                )
            updated = updated.replace(SAADC_OLD_IRQ_CLEAR, SAADC_NEW_IRQ_CLEAR, 1)
        elif SAADC_NEW_IRQ_CLEAR not in updated:
            raise RuntimeError(
                f"{path}: SAADC patch marker exists but IRQ-clear call is unknown"
            )
    else:
        _require_once(updated, SAADC_STOP_ANCHOR, path, "SAADC STOP/disable")
        replacement = (
            b"\t\tnrf_saadc_task_trigger(NRF_SAADC, NRF_SAADC_TASK_STOP);\n"
            b"\t\t/* ZMK_SAADC_LOW_POWER_STOP_SEQUENCE_V1\n"
            b"\t\t * Clear STOPPED and the latched NVIC pending bit before disabling\n"
            b"\t\t * the SAADC analog core. Use the IRQ-clear API from nrfx_glue.\n"
            b"\t\t */\n"
            b"\t\tnrf_saadc_event_clear(NRF_SAADC, NRF_SAADC_EVENT_STOPPED);\n"
            b"\t\t/* ZMK_SAADC_IRQ_PENDING_CLEAR_V2 */\n"
            b"\t\tNRFX_IRQ_PENDING_CLEAR(DT_INST_IRQN(0));\n"
            b"\t\tnrf_saadc_disable(NRF_SAADC);"
        )
        updated = updated.replace(SAADC_STOP_ANCHOR, replacement, 1)

    if SAADC_GLUE_INCLUDE not in updated:
        _require_once(updated, SAADC_INCLUDE_ANCHOR, path, "<zephyr/irq.h> include")
        updated = updated.replace(
            SAADC_INCLUDE_ANCHOR,
            SAADC_INCLUDE_ANCHOR + SAADC_GLUE_INCLUDE,
            1,
        )

    if SAADC_NEW_IRQ_CLEAR not in updated:
        raise RuntimeError(f"{path}: NRFX IRQ pending-clear call was not installed")
    if SAADC_OLD_IRQ_CLEAR in updated:
        raise RuntimeError(f"{path}: obsolete irq_clear_pending() call remains")
    if SAADC_IRQ_MARKER not in updated:
        updated = updated.replace(
            SAADC_NEW_IRQ_CLEAR,
            b"/* " + SAADC_IRQ_MARKER + b" */\n\t\t" + SAADC_NEW_IRQ_CLEAR,
            1,
        )

    return Change(path, original, updated, SAADC_PATCH_MARKER)


def _patch_spim(path: Path) -> Change:
    if not path.is_file():
        raise RuntimeError(f"file not found: {path}")

    original = path.read_bytes()
    if SPIM_PATCH_MARKER in original:
        return Change(path, original, original, SPIM_PATCH_MARKER)

    anchor = (
        b"        nrfy_spim_disable(p_spim);\n"
        b"    }"
    )
    replacement = (
        b"        nrfy_spim_disable(p_spim);\n"
        b"#if NRFX_CHECK(USE_WORKAROUND_FOR_ANOMALY_195)\n"
        b"        /* ZMK_SPIM3_ANOMALY_195_AFTER_EACH_DISABLE_V1 */\n"
        b"        if (p_spim == NRF_SPIM3) {\n"
        b"            *(volatile uint32_t *)0x4002F004 = 1;\n"
        b"        }\n"
        b"#endif\n"
        b"    }"
    )
    _require_once(original, anchor, path, "nrfx SPIM disable block")
    updated = original.replace(anchor, replacement, 1)

    if SPIM_PATCH_MARKER not in updated:
        raise RuntimeError(f"{path}: SPIM3 patch marker was not installed")

    return Change(path, original, updated, SPIM_PATCH_MARKER)


def _patch_widget(path: Path) -> Change:
    """Install the complete Corne-specific widget over the pinned pristine source."""
    if not path.is_file():
        raise RuntimeError(f"file not found: {path}")
    original = path.read_bytes()
    replacement_path = Path(__file__).with_name("ws2812_widget.c")
    updated = replacement_path.read_bytes().replace(b"\r\n", b"\n")
    required = (
        WIDGET_PATCH_MARKER,
        b"acquire_widget_strip_locked",
        b"release_widget_strip_locked",
        b"zmk_rgb_underglow_widget_set_idle",
        b"fallback_ms = timeout_ms + 10000LL",
    )
    if not all(marker in updated for marker in required):
        raise RuntimeError(f"{replacement_path}: invalid V5 widget replacement")
    normalized = original.replace(b"\r\n", b"\n")
    if normalized == updated:
        return Change(path, original, original, WIDGET_PATCH_MARKER)
    expected_sha256 = "f2e73a4f9c59b26078931f6cbe730b8ac294ece99988b2467148e27a227c8c70"
    if hashlib.sha256(normalized).hexdigest() != expected_sha256:
        raise RuntimeError(
            f"{path}: source does not match pristine a8674a9 src/widget.c; "
            "restore the pinned source before applying V5."
        )
    return Change(path, original, updated, WIDGET_PATCH_MARKER)


def build_changes(paths: list[Path]) -> list[Change]:
    if len(paths) != 3:
        raise ValueError("exactly three source paths are required")

    saadc_path, spim_path, widget_path = paths
    changes: list[Change] = []
    errors: list[str] = []

    for patcher, path in (
        (_patch_saadc, saadc_path),
        (_patch_spim, spim_path),
        (_patch_widget, widget_path),
    ):
        try:
            changes.append(patcher(path))
        except (OSError, RuntimeError) as exc:
            errors.append(str(exc))

    if errors:
        raise RuntimeError("No files changed:\n- " + "\n- ".join(errors))

    return changes


def atomic_write(path: Path, data: bytes, mode: int | None = None) -> None:
    fd, temp_name = tempfile.mkstemp(prefix=path.name + ".", suffix=".tmp", dir=path.parent)
    try:
        with os.fdopen(fd, "wb") as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
        if mode is not None:
            os.chmod(temp_name, mode)
        os.replace(temp_name, path)
    except Exception:
        try:
            os.unlink(temp_name)
        except FileNotFoundError:
            pass
        raise


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("saadc_source", type=Path, help="Zephyr drivers/adc/adc_nrfx_saadc.c")
    parser.add_argument("spim_source", type=Path, help="hal/nordic/nrfx/drivers/src/nrfx_spim.c")
    parser.add_argument("widget_source", type=Path, help="zmk-ws2812-driver/src/widget.c")
    args = parser.parse_args()

    paths = [args.saadc_source, args.spim_source, args.widget_source]
    changes = build_changes(paths)
    pending = [change for change in changes if change.updated != change.original]

    if not pending:
        print("SAADC, SPIM3 and WS2812 idle-power V5 patches are already applied.")
        return 0

    backups: list[tuple[Path, bytes]] = []
    for change in pending:
        backup = change.path.with_name(change.path.name + ".before_power_patch.bak")
        if backup.exists():
            raise RuntimeError(f"backup already exists: {backup}; no source changed")
        backups.append((backup, change.original))

    try:
        for backup, original in backups:
            backup.write_bytes(original)
        for change in pending:
            mode = stat.S_IMODE(change.path.stat().st_mode)
            atomic_write(change.path, change.updated, mode)
    except Exception:
        for change in pending:
            if change.path.exists() and change.path.read_bytes() != change.original:
                atomic_write(
                    change.path,
                    change.original,
                    stat.S_IMODE(change.path.stat().st_mode),
                )
        raise

    for change in pending:
        print(f"Patched: {change.path}")
        print(f"Backup:  {change.path.name}.before_power_patch.bak")

    print("All firmware power patches applied successfully.")
    print("SAADC IRQ clearing uses NRFX_IRQ_PENDING_CLEAR.")
    print("SPIM3 Anomaly 195 workaround runs after every SPIM3 disable.")
    print("WS2812 V5 uses the RGB rail arbiter and a peripheral idle fallback.")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, RuntimeError, ValueError) as exc:
        raise SystemExit(f"power patch: {exc}")
