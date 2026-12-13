#!/usr/bin/env python3
"""Publish only address-checked Corne application images, never bootloader/SD.
For old UF2 0.6.0, oversized applications use application-only serial DFU.
No firmware trimming, no partition changes, no device access.
"""
import argparse
import binascii
import hashlib
import json
from pathlib import Path
import re
import struct
import tempfile
import zipfile

APP_START = 0x26000
LEGACY_END = 0xAD000
APP_END = 0xEC000
FAMILY = 0xADA52840
MAGIC = (0x0A324655, 0x9E5D5157, 0x0AB16F30)
PAYLOAD = 256
NAMES = {"eyelash_corne_studio_left", "eyelash_corne_right",
         "settings_reset_left", "settings_reset_right"}

def require(ok, message):
    if not ok:
        raise ValueError(message)

def validate(uf2, binary):
    """Zephyr 3.5 generates UF2 from zmk.bin with zero-padded 256B blocks."""
    require(len(binary) >= 8, "empty/truncated application")
    require(len(binary) <= APP_END - APP_START, "binary overlaps settings")
    count = (len(binary) + PAYLOAD - 1) // PAYLOAD
    require(len(uf2) == count * 512, "UF2 block count differs from binary")
    require(APP_START + count * PAYLOAD <= APP_END, "UF2 overlaps settings")
    expected = binary.ljust(count * PAYLOAD, b"\0")
    seen = set()
    for i in range(count):
        b = uf2[i*512:(i+1)*512]
        a, c, flags, addr, size, no, total, fam = struct.unpack_from("<8I", b)
        require((a, c, struct.unpack_from("<I", b, 508)[0]) == MAGIC,
                "invalid UF2 magic")
        require(flags == 0x2000 and fam == FAMILY and size == PAYLOAD,
                "not a generic nRF52840 application UF2")
        require(total == count and 0 <= no < count and no not in seen,
                "missing/duplicate/invalid block number")
        require(addr == APP_START + no * PAYLOAD, "unexpected UF2 address")
        require(b[32:32+PAYLOAD] == expected[no*PAYLOAD:(no+1)*PAYLOAD],
                "UF2 payload differs from linked binary")
        seen.add(no)
    sp, pc = struct.unpack_from("<II", binary)
    require(0x20000000 < sp <= 0x20040000 and sp % 4 == 0, "invalid initial stack")
    require(pc & 1 and APP_START <= (pc & ~1) < APP_START + len(binary),
            "invalid application reset vector")
    return APP_START + count * PAYLOAD

def init_packet(payload):
    """Legacy Nordic SDK11 DFU init format, not Secure DFU."""
    crc = binascii.crc_hqx(payload, 0xffff)
    meta = {"device_type": 0x0052, "device_revision": 0xffff,
            "application_version": 0xffffffff, "softdevice_req": [0xB6],
            "firmware_crc16": crc}
    packet = struct.pack("<HHIHHH", 0x0052, 0xffff, 0xffffffff, 1, 0xB6, crc)
    return meta, packet

def check_package(path, payload):
    """Check the exact legacy init packet, application bytes and package scope."""
    with zipfile.ZipFile(path) as z:
        names = z.namelist()
        require(len(names) == len(set(names)), "duplicate DFU file")
        manifest = json.loads(z.read("manifest.json"))["manifest"]
        require(set(manifest) == {"application", "dfu_version"} and
                manifest["dfu_version"] == 0.5, "DFU must contain legacy application only")
        app = manifest["application"]
        bin_name, dat_name = app["bin_file"], app["dat_file"]
        require(bin_name == "corne_application.bin" and dat_name == "corne_application.dat",
                "invalid DFU member names")
        require(set(names) == {"manifest.json", bin_name, dat_name}, "unexpected DFU files")
        require(z.read(bin_name) == payload, "DFU application differs from linked binary")
        meta, packet = init_packet(payload)
        require(app.get("init_packet_data") == meta, "incorrect DFU init metadata")
        require(z.read(dat_name) == packet, "incorrect DFU init packet or CRC")

def genpkg(binary, package):
    # The SDK11 single-bank serial protocol accepts a word-aligned raw application.
    payload = binary + b"\\xff" * (-len(binary) % 4)
    meta, packet = init_packet(payload)
    manifest = {"manifest": {"dfu_version": 0.5, "application": {
        "bin_file": "corne_application.bin", "dat_file": "corne_application.dat",
        "init_packet_data": meta}}}
    with zipfile.ZipFile(package, "w", compression=zipfile.ZIP_STORED) as z:
        z.writestr("corne_application.bin", payload)
        z.writestr("corne_application.dat", packet)
        z.writestr("manifest.json", json.dumps(manifest, indent=2))
    check_package(package, payload)

def publish(uf2_path, bin_path, out, name, commit, generator=genpkg):
    require(name in NAMES, "unexpected build target")
    require(re.fullmatch(r"[0-9a-fA-F]{40}", commit) is not None, "invalid commit")
    uf2, binary = uf2_path.read_bytes(), bin_path.read_bytes()
    end = validate(uf2, binary)
    legacy_ok = end <= LEGACY_END
    # Fail closed: never publish an oversized UF2 under any filename.
    # Output dir is newly created for each matrix job.
    require(not out.exists(), "artifact directory already exists")
    with tempfile.TemporaryDirectory(prefix="corne-publish-", dir=out.parent) as td:
        staging = Path(td) / "artifacts"
        staging.mkdir()
        if legacy_ok:
            name_out = name + ".uf2"
            (staging / name_out).write_bytes(uf2)
            method = "UF2"
        else:
            require(not name.startswith("settings_reset"), "oversized reset image")
            name_out = name + "_APP_ONLY_DFU.zip"
            generator(binary, staging / name_out)
            check_package(staging / name_out, binary + b"\xff" * (-len(binary) % 4))
            method = "SERIAL_DFU_APPLICATION_ONLY"
            instructions = (
                "This is NOT a UF2 file. Do not copy it onto NICENANO.\n"
                "It contains ONLY the Corne application for S140 6.1.1, not the bootloader or SoftDevice.\n"
                "Read INFO_UF2.TXT on the target half: Board-ID nRF52840-nicenano, S140 version 6.1.1.\n"
                "Close Studio, connect ONLY the target half, double-reset, identify its bootloader COM port.\n"
                "Keep power and USB connected. Do not use Settings Reset first.\n"
                "Install: py -m pip install --user adafruit-nrfutil==0.5.3.post16\n"
                "Example (replace COM4 with the actual bootloader port):\n"
                f'py -m nordicsemi --verbose dfu serial --package "{name_out}" -p COM4 -b 115200 --singlebank\n'
                "Run from the folder containing the package; do not extract the inner ZIP.\n"
                "If DFU fails, stop; do not update the bootloader or retry blindly.\n"
                "Serial DFU transfers the entire application and validates it; hardware boot is still a separate test.\n")
            (staging / (name + "_DFU_README.txt")).write_text(instructions, encoding="utf-8")
        report = {
            "target": name, "commit": commit, "start": f"0x{APP_START:X}",
            "end_exclusive": f"0x{end:X}", "binary_bytes": len(binary),
            "uf2_payload_bytes": end - APP_START,
            "legacy_uf2_limit_exclusive": f"0x{LEGACY_END:X}",
            "legacy_uf2_compatible": legacy_ok,
            "settings_start": f"0x{APP_END:X}",
            "method": method, "file": name_out,
            "binary_sha256": hashlib.sha256(binary).hexdigest(),
            "file_sha256": hashlib.sha256((staging/name_out).read_bytes()).hexdigest(),
            "hardware_tested": False,
        }
        (staging / (name + "_flash_report.json")).write_text(
            json.dumps(report, indent=2) + "\n", encoding="utf-8")
        print(json.dumps(report, indent=2))
        staging.rename(out)
    return report

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--uf2", type=Path, required=True)
    p.add_argument("--bin", type=Path, required=True)
    p.add_argument("--output", type=Path, required=True)
    p.add_argument("--name", required=True)
    p.add_argument("--commit", required=True)
    args = p.parse_args()
    publish(args.uf2, args.bin, args.output, args.name, args.commit)

if __name__ == "__main__":
    main()
