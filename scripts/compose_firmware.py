#!/usr/bin/env python3
"""Join ordered source fragments verbatim; never insert includes or newlines."""
import argparse
import json
import os
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]

def compose(write=False):
    spec = json.loads((ROOT / "firmware/sources.json").read_text())
    for output, item in spec.items():
        out = ROOT / output
        data = b"".join((ROOT / p).read_bytes() for p in item["parts"])
        if write:
            tmp = out.with_suffix(".tmp")
            tmp.write_bytes(data)
            os.replace(tmp, out)
        elif not out.is_file() or out.read_bytes() != data:
            raise SystemExit(f"Stale generated source: {output}. Run scripts/compose_firmware.py --write")
        print(f"OK: {output}, {len(data)} bytes")

if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--check", action="store_true")
    mode.add_argument("--write", action="store_true")
    args = parser.parse_args()
    compose(args.write)
