#!/usr/bin/env python3
"""Install V8 activity and existing-heartbeat synchronization on pinned sources."""
from pathlib import Path
import argparse
import hashlib
import os
import tempfile

PATCHES = (
    ("app/src/activity.c", "activity_v8.c",
     "b67ad17db3aeb10fdede62183dfb8b319019ff916051d8adf7c1bb80a86c911e",
     b"CORNE_ACTIVITY_SLEEP_V8"),
    ("src/behaviors/behavior_ws2812_activity_sync.c", "behavior_ws2812_activity_sync_v8.c",
     "6fd6388d11a89f2321465f2cde4faf6490261b4316feab3f1310b68b2b8dfe33",
     b"CORNE_REMOTE_ACTIVITY_V8"),
)

def normalize(data):
    return data.replace(b"\r\n", b"\n")

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("zmk_dir", type=Path)
    parser.add_argument("widget_dir", type=Path)
    args = parser.parse_args()
    pending = []
    for directory, (relative, replacement, digest, marker) in zip(
            (args.zmk_dir, args.widget_dir), PATCHES):
        target = directory / relative
        old = target.read_bytes()
        new = Path(__file__).with_name(replacement).read_bytes()
        if marker not in new:
            raise RuntimeError(f"Missing V8 marker: {replacement}")
        if normalize(old) == normalize(new):
            continue
        if hashlib.sha256(normalize(old)).hexdigest() not in (digest,
                "95cb864a6eedf889ed64d4655eeadeffcad451feb5a0281572040a39d8bf2097" if replacement == "activity_v8.c" else digest):
            raise RuntimeError(f"Unexpected upstream source: {target}; restore pinned revision")
        pending.append((target, old, new))
    # Validate all files before replacing either.
    written = []
    try:
        for target, old, new in pending:
            with tempfile.NamedTemporaryFile(dir=target.parent, delete=False) as out:
                temp = Path(out.name)
                out.write(new)
            try:
                os.chmod(temp, target.stat().st_mode & 0o777)
                os.replace(temp, target)
                written.append((target, old))
            finally:
                temp.unlink(missing_ok=True)
    except Exception:
        for target, old in written:
            target.write_bytes(old)
        raise
    print("Corne V8 activity/heartbeat patch installed or already current.")

if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError) as exc:
        raise SystemExit(f"V8 activity patch: {exc}")
