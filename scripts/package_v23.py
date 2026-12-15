#!/usr/bin/env python3
"""V23: record linked sizes and publish only complete legacy-compatible UF2."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import tempfile
import shutil
import subprocess

APP_START = 0x26000
LEGACY_END = 0xAD000
RELEASE_BUDGET = 500 * 1024  # Maximum padded application bytes, not UF2 container size.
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


PROFILES = {"stock_display", "direct_display", "reset"}
BASELINE = {"eyelash_corne_studio_left": 606964,
            "eyelash_corne_right": 309744,
            "settings_reset_left": 46188,
            "settings_reset_right": 46188}

def sha(data):
    return hashlib.sha256(data).hexdigest()

def profile_check(config, target, profile):
    require(target in NAMES and profile in PROFILES, "unknown target/profile")
    cfg = set(config.splitlines())
    def enabled(key):
        return "CONFIG_" + key + "=y" in cfg
    display = ("SHIELD_NICE_VIEW", "ZMK_DISPLAY", "DISPLAY", "LVGL",
               "NICE_VIEW_WIDGET_STATUS", "ZMK_DISPLAY_STATUS_SCREEN_CUSTOM",
               "LV_USE_CANVAS", "LV_USE_IMG", "LV_COLOR_DEPTH_1")
    if target.startswith("settings_reset"):
        require(profile=="reset" and enabled("ZMK_SETTINGS_RESET_ON_START") and not enabled("ZMK_BLE"),
                "wrong stock reset configuration")
        require(not any(enabled(x) for x in display[:4]+("CORNE_DIRECT_DISPLAY","LS0XX")),
                "display in reset firmware")
    else:
        require(profile in ("stock_display","direct_display") and not enabled("ZMK_SETTINGS_RESET_ON_START"),
                "normal application must not reset settings at boot")
        if profile=="stock_display":
            require(all(enabled(x) for x in display) and not enabled("CORNE_DIRECT_DISPLAY"),
                    "stock nice_view/LVGL missing")
        else:
            require(all(enabled(x) for x in ("SHIELD_NICE_VIEW","ZMK_DISPLAY","DISPLAY","LS0XX","CORNE_DIRECT_DISPLAY")),
                    "direct renderer or physical nice_view driver missing")
            # Zephyr 3.5 can expose default LV_* choices even when the
            # top-level LVGL library is not built. Those are inert, as
            # observed in both actual V23.2 final Kconfigs.
            require(not any(enabled(x) for x in
                            ("LVGL","NICE_VIEW_WIDGET_STATUS","ZMK_DISPLAY_STATUS_SCREEN_CUSTOM")),
                    "stock LVGL widget still enabled")
            # linked_display_check() verifies actual linker input/symbols;
            # never infer a linked font from a default Kconfig choice.
            require(enabled("ZMK_WPM")==target.endswith("_left"), "original WPM role policy changed")
        require(not enabled("ZMK_DISPLAY_BLANK_ON_IDLE"), "stock display idle policy changed")
        require(not enabled("ZMK_BACKLIGHT"), "separate PWM backlight unexpectedly enabled")

def linked_display_check(z, profile):
    if profile!="direct_display":return
    maps=[z/n for n in ("zmk.map","zephyr_final.map","zephyr.map")]
    path=next((p for p in maps if p.is_file() and p.stat().st_size),None)
    require(path is not None,"direct display final linker map missing")
    m=path.read_text()
    require(all(x in m for x in ("corne_direct.c.obj","corne_direct_render.c.obj","ls0xx.c.obj","zmk_display_init")),
            "direct display not linked")
    require(not re.search(r"(?m)^LOAD .*?(?:[/]lvgl[/]|libmodules__lvgl\.a)",m)
            and not re.search(r"\blv_font_(?:montserrat|unscii)\w*\b",m)
            and not re.search(r"(?m)^\s*0x[0-9a-fA-F]+\s+lv_init\s*$",m),
            "LVGL library or original font is still linked")

def inspect(build, target, profile, commit):
    require(re.fullmatch(r"[0-9a-fA-F]{40}",commit) is not None,"invalid commit")
    z=build/"zephyr"
    cfg=(z/".config").read_text()
    profile_check(cfg,target,profile)
    linked_display_check(z,profile)
    uf2=(z/"zmk.uf2").read_bytes()
    binary=(z/"zmk.bin").read_bytes()
    end=validate(uf2,binary)
    return {
        "target":target,"commit":commit,"display_profile":profile,
        "start":f"0x{APP_START:X}","end_exclusive":f"0x{end:X}",
        "binary_bytes":len(binary),"uf2_payload_bytes":end-APP_START,
        "legacy_uf2_limit_exclusive":f"0x{LEGACY_END:X}",
        "legacy_uf2_compatible":end<=LEGACY_END,
        "legacy_headroom_bytes":LEGACY_END-end,
        "release_budget_bytes":RELEASE_BUDGET,
        "release_budget_compatible":end-APP_START<=RELEASE_BUDGET,
        "release_headroom_bytes":RELEASE_BUDGET-(end-APP_START),
        "settings_start":f"0x{APP_END:X}",
        "v22_baseline_binary_bytes":BASELINE[target],
        "binary_savings_vs_v22_bytes":BASELINE[target]-len(binary),
        "binary_sha256":sha(binary),"file_sha256":sha(uf2),
        "config_sha256":sha(cfg.encode()),
        "hardware_tested":False,
    }

def write_json(path, data):
    path.write_text(json.dumps(data,indent=2)+"\n",encoding="utf-8")

def record(build, audit, target, profile, commit):
    report=inspect(build,target,profile,commit)
    candidate=audit/profile
    candidate.mkdir(parents=True,exist_ok=False)
    z=build/"zephyr"
    maps=[z/n for n in ("zmk.map","zephyr_final.map","zephyr.map")]
    final_map=next((p for p in maps if p.is_file() and p.stat().st_size),None)
    require(final_map is not None,"final linker map missing")
    elf=z/"zmk.elf"
    require(elf.is_file() and elf.stat().st_size>0,"final ELF missing")
    shutil.copyfile(final_map,candidate/"final-linker.map")
    shutil.copyfile(elf,candidate/"zmk.elf")
    shutil.copyfile(z/".config",candidate/"kconfig.txt")
    # Exact ELF and map are mandatory; the nm text report is supplementary.
    cache=(build/"CMakeCache.txt")
    if cache.is_file():
        m=re.search(r"^CMAKE_NM:[^=]+=(.+)$",cache.read_text(),re.M)
        if m and Path(m.group(1)).is_file():
            q=subprocess.run([m.group(1),"-S","--size-sort","--radix=d",str(elf)],
                             capture_output=True,text=True)
            if q.returncode==0:
                (candidate/"symbols-by-size.txt").write_text(q.stdout)
    write_json(candidate/"size.json",report)
    print(json.dumps(report,indent=2))
    return report

def publish(build,audit,out,target,profile,commit):
    # Re-evaluate the actual bytes after all source/config checks, and compare
    # with the archived candidate. Do not publish ANY oversized or stale UF2.
    report=inspect(build,target,profile,commit)
    saved=json.loads((audit/profile/"size.json").read_text())
    require(saved==report,"candidate changed after size audit")
    require(report["legacy_uf2_compatible"],
            "V23 exceeds UF2 0.6.0 limit. No flash artifact will be published.")
    require(report["release_budget_compatible"],
            "V35 exceeds the 500 KiB release budget. "
            f"Padded application: {report['uf2_payload_bytes']} bytes; "
            f"maximum: {RELEASE_BUDGET} bytes. "
            "No flash artifact will be published.")
    require(not out.exists(),"artifact directory already exists")
    with tempfile.TemporaryDirectory(prefix="v23-publish-",dir=out.parent) as td:
        stage=Path(td)/"artifacts"
        stage.mkdir()
        # Stock display firmware keeps the traditional four artifact names.
        filename=target+".uf2"
        destination=stage/("Recovery" if target.startswith("settings_reset") else "")
        destination.mkdir(parents=True,exist_ok=True)
        shutil.copyfile(build/"zephyr/zmk.uf2",destination/filename)
        report.update({"method":"UF2","file":str((destination/filename).relative_to(stage))})
        reports=stage/"Reports";reports.mkdir()
        write_json(reports/(target+"_flash_report.json"),report)
        stage.rename(out)
    print(json.dumps(report,indent=2))
    return report

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("command",choices=("record","publish"))
    p.add_argument("--build",type=Path,required=True)
    p.add_argument("--audit",type=Path,required=True)
    p.add_argument("--target",required=True)
    p.add_argument("--profile",choices=sorted(PROFILES),required=True)
    p.add_argument("--commit",required=True)
    p.add_argument("--output",type=Path)
    a=p.parse_args()
    if a.command=="record":
        record(a.build,a.audit,a.target,a.profile,a.commit)
    else:
        require(a.output is not None,"missing output directory")
        publish(a.build,a.audit,a.output,a.target,a.profile,a.commit)

if __name__=="__main__":
    main()
