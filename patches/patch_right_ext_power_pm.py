#!/usr/bin/env python3
"""Install the verified Corne EXT_POWER driver on both halves.
Historical filename retained for compatibility with existing repositories.
Only the raw rail driver is replaced; RGB settings remain persistent.
"""
from pathlib import Path
import argparse
import hashlib
import os
import stat
import tempfile

UPSTREAM_SHA256 = "3d0a2ef19e6ba11c296435dae7576a08fece9ae0327c1ac75dba759d88c5b945"
PREVIOUS_V37_SHA256 = "0a29097a5e83fbebd314bd5398ea28b5669839566351bd36b9c34a1131e22ebf"
MARKER = b"CORNE_EXT_POWER_PM_V8"

def normalized(data):
    return data.replace(b"\r\n", b"\n")

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("zmk_dir", type=Path)
    args = parser.parse_args()
    path = args.zmk_dir / "app/src/ext_power_generic.c"
    replacement = Path(__file__).with_name("ext_power_generic.c")
    old = path.read_bytes()
    new = replacement.read_bytes()
    if MARKER not in new:
        raise RuntimeError("missing V8 marker in the replacement driver")
    if old == new:
        print("EXT_POWER V8 already installed")
        return
    if hashlib.sha256(normalized(old)).hexdigest() not in (UPSTREAM_SHA256, PREVIOUS_V37_SHA256):
        raise RuntimeError("unexpected ZMK EXT_POWER source; restore pinned edf5c08")
    mode = stat.S_IMODE(path.stat().st_mode)
    fd, temporary = tempfile.mkstemp(prefix=path.name+".", dir=path.parent)
    try:
        with os.fdopen(fd, "wb") as out:
            out.write(new)
        os.chmod(temporary, mode)
        os.replace(temporary, path)
    finally:
        if os.path.exists(temporary):
            os.unlink(temporary)
    print("Corne EXT_POWER V8 installed; runtime rail state is not saved to flash")

if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError) as exc:
        raise SystemExit(f"EXT_POWER V8: {exc}")
