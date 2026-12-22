#!/usr/bin/env python3
"""Install the vendored battery-percent integration on the pinned ZMK v0.3.0."""
import hashlib
import sys
from pathlib import Path

UPSTREAM_SHA256 = "152753e9646ba980f33f79184f4c7b08b79716ff3b2da3a61f4c9f78d23a1fc4"
PREVIOUS_V37_SHA256 = "f4ba744b4ff3a070973bcd635ecf75befd1893a12f41fc1cccdd7f0bcf0cb6ce"
PREVIOUS_V11_SHA256 = "adbdb243b8c4913eb5d6346c88fc9a2c24158ce3601e49f09d1fcd075e5a10f1"
PREVIOUS_V6_SHA256 = "dc34616c8a25d21a99810dcd50abbf0ff0dfabb43c9ccb73ae97cc06ff5312f3"
ANCHOR = "target_sources_ifdef(CONFIG_ZMK_BATTERY_REPORTING app PRIVATE src/battery.c)"
LIB_LINE = "target_sources_ifdef(CONFIG_ZMK_BATTERY_REPORTING app PRIVATE src/corne_battery_percent/battery_percent.c)"
LIB_FILES = ("battery_percent.c", "battery_percent.h", "LICENSE")


def main():
    if len(sys.argv) != 2:
        raise SystemExit("Usage: patch_battery_soc.py ZMK_DIR")
    app = Path(sys.argv[1]) / "app"
    target = app / "src/battery.c"
    cmake = app / "CMakeLists.txt"
    source = Path(__file__).parent
    original = target.read_bytes().replace(b"\r\n", b"\n")
    replacement = (source / "battery_reporting.c").read_bytes()
    if original != replacement and hashlib.sha256(original).hexdigest() not in (UPSTREAM_SHA256, PREVIOUS_V6_SHA256, PREVIOUS_V11_SHA256, PREVIOUS_V37_SHA256):
        raise SystemExit(f"{target}: unsupported source; restore pinned upstream battery.c")
    if b"CORNE_BATTERY_PERCENT_V12" not in replacement:
        raise SystemExit("Missing battery-percent integration marker")
    cmake_text = cmake.read_text()
    if cmake_text.count(ANCHOR) != 1 or cmake_text.count(LIB_LINE) > 1:
        raise SystemExit(f"{cmake}: unexpected battery build configuration")
    if LIB_LINE not in cmake_text:
        cmake_text = cmake_text.replace(ANCHOR, ANCHOR + "\n" + LIB_LINE, 1)
    vendor = source / "battery-percent"
    payload = {name: (vendor / name).read_bytes() for name in LIB_FILES}
    if not all(payload.values()):
        raise SystemExit("Missing or empty battery-percent source")
    dest = app / "src/corne_battery_percent"
    dest.mkdir(parents=True, exist_ok=True)
    for name, data in payload.items():
        (dest / name).write_bytes(data)
    target.write_bytes(replacement)
    cmake.write_text(cmake_text)
    print("Corne battery-percent V12 installed")


if __name__ == "__main__":
    main()
