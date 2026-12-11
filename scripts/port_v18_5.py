#!/usr/bin/env python3
"""Corne V18.5: compatibility of pinned DYA modules with ZMK 0.3.0.

The full replacement sources were derived from the actual V18.4 build audit.
This stage participates in install_v18.py's existing edit plan, before its
writes. It is never invoked on the right or settings-reset builds.
"""
import hashlib
import json
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OVERLAY = ROOT / "dya/v18_5"

def require(ok, msg):
    if not ok:
        raise RuntimeError("V18.5 compatibility: " + msg)

def normalized(data):
    return data.replace(b"\r\n", b"\n")

def digest(data):
    return hashlib.sha256(normalized(data)).hexdigest()

def manifest():
    return json.loads((OVERLAY / "manifest.json").read_text(encoding="utf-8"))

def git(path, *args):
    return subprocess.check_output(["git", "-C", str(path), *args], text=True).strip()

def check_dependencies(base, spec):
    require(git(base/"zmk", "rev-parse", "HEAD") == spec["zmk_commit"],
            "unexpected ZMK revision")
    require(git(base/"zephyr", "rev-parse", "HEAD").startswith(spec["zephyr_commit_prefix"]),
            "unexpected Zephyr revision")
    for name, revision in spec["modules"].items():
        require(git(base/"modules"/name, "rev-parse", "HEAD") == revision,
                "unexpected module revision: " + name)
    zephyr = base / "zephyr"
    # The GNU link wrapper depends on the original ABI and on separate
    # translation units. Check the actual checkout, not a model of Zephyr.
    paths = ["subsys/bluetooth/host/gatt_internal.h",
             "subsys/bluetooth/host/gatt.c",
             "subsys/bluetooth/host/att.c"]
    for rel in paths:
        require(subprocess.run(["git", "-C", str(zephyr), "diff", "--quiet",
                                "HEAD", "--", rel]).returncode == 0,
                "unexpected change to Zephyr Bluetooth source: " + rel)
    header, gatt, att = [(zephyr / rel).read_text(encoding="utf-8") for rel in paths]
    abi = (r"\buint8_t\s+bt_gatt_check_perm\s*\(\s*struct bt_conn\s*\*\s*conn\s*,"
           r"\s*const struct bt_gatt_attr\s*\*\s*attr\s*,\s*uint16_t\s+mask\s*\)")
    require(re.search(abi+r"\s*;", header) and re.search(abi+r"\s*\{", gatt),
            "unsupported bt_gatt_check_perm signature")
    mask = re.search(r"(?m)^#define\s+BT_GATT_PERM_READ_MASK\s+\(([^\)]*)\)", header)
    require(mask and set(re.findall(r"BT_GATT_PERM_[A-Z_]+", mask.group(1))) ==
            {"BT_GATT_PERM_READ", "BT_GATT_PERM_READ_ENCRYPT",
             "BT_GATT_PERM_READ_AUTHEN", "BT_GATT_PERM_READ_LESC"},
            "unexpected read mask")
    require(len(re.findall(r"bt_gatt_check_perm\s*\(\s*conn\s*,\s*attr\s*,"
                           r"\s*BT_GATT_PERM_READ_MASK\s*\)", att)) >= 2,
            "expected ATT read checks not found")

def plan_files(base, pending, spec):
    """Return a complete edit plan; perform no writes.

    V18.2's Default Layer API port is already present in pending. The audited
    inputs are the post-V18.4 sources, so use that planned content in place
    of reading the unported checkout for those files.
    """
    result = {}
    for row in spec["files"]:
        dest = base / row["target"]
        require(dest.is_file(), "missing source: " + row["target"])
        previous = pending[dest] if dest in pending else dest.read_bytes()
        require(digest(previous) == row["before_sha256_lf"],
                "audited preimage mismatch: " + row["target"] +
                " (actual " + digest(previous) + ")")
        new = normalized((OVERLAY / row["file"]).read_bytes())
        require(digest(new) == row["after_sha256_lf"],
                "replacement checksum mismatch: " + row["file"])
        result[dest] = new
    return result

def plan(base, pending):
    spec = manifest()
    check_dependencies(base, spec)
    return plan_files(base, pending, spec)

def verify(base):
    spec = manifest()
    check_dependencies(base, spec)
    for row in spec["files"]:
        path = base / row["target"]
        require(path.is_file() and digest(path.read_bytes()) == row["after_sha256_lf"],
                "incorrect installed source: " + row["target"])
    print("V18.5: all nine DYA compatibility sources verified; Zephyr GATT/ATT sources unchanged")
