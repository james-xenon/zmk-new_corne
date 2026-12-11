#!/usr/bin/env python3
"""Apply exact pinned split fixes; verify all upstream inputs before writes."""
import hashlib
from pathlib import Path
import sys

def norm(data):
    return data.replace(b"\r\n", b"\n")

def replace_once(data, old, new):
    if data.count(old) != 1:
        raise RuntimeError("unexpected split patch anchor")
    return data.replace(old, new, 1)

def main():
    zmk, widget = map(Path, sys.argv[1:3])
    manual = Path(__file__).with_name("behavior_sleep_source_v9.c").read_bytes()
    items = [
        (zmk / "app/src/split/bluetooth/central.c", "c82daf9d0b9423264375edb224123857f6c8f7d210eda065b6330add77ac651a", b"CORNE_RECONNECT_SNAPSHOT_V9", lambda s: replace_once(replace_once(s,
            b"static uint8_t split_central_chrc_discovery_func(",
            b"/* CORNE_RECONNECT_SNAPSHOT_V9 */\nvoid corne_right_layers_resync(void);\n\nstatic uint8_t split_central_chrc_discovery_func("),
            b"slot->run_behavior_handle = bt_gatt_attr_value_handle(attr);",
            b"slot->run_behavior_handle = bt_gatt_attr_value_handle(attr);\n            corne_right_layers_resync();")),
        (zmk / "app/src/split/peripheral.c", "9a8718da20b349071acbcdff3b664edbe234eb0dcd5efcc90aed47dfc6d8bc68", b"CORNE_SPLIT_RETURN_V9", lambda s: replace_once(s,
            b"        }\n    }\n    default:\n        LOG_WRN(\"Unhandled command type %d\", cmd.type);",
            b"        }\n        /* CORNE_SPLIT_RETURN_V9: do not fall through after invocation. */\n        return err;\n    }\n    default:\n        LOG_WRN(\"Unhandled command type %d\", cmd.type);")),
        (widget / "src/behavior_sleep_source.c", "cc0aaae5d59456422c2bc82def539b71582dac0d432bab53df110637b1d97217", b"CORNE_MANUAL_SLEEP_V13", lambda s: manual),
    ]
    pending = []
    for path, digest, marker, transform in items:
        old = norm(path.read_bytes())
        if marker in old:
            if path.name == "behavior_sleep_source.c" and old != norm(manual):
                raise RuntimeError(f"unexpected installed V9 source: {path}")
            continue
        if hashlib.sha256(old).hexdigest() != digest:
            raise RuntimeError(f"unexpected pinned source: {path}")
        new = transform(old)
        if marker not in new:
            raise RuntimeError(f"missing V9 marker: {path}")
        pending.append((path, new))
    for path, new in pending:
        path.write_bytes(new)
    print("Corne V9 split and manual sleep patches verified")

if __name__ == "__main__":
    main()
