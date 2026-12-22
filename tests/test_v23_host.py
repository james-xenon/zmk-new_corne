#!/usr/bin/env python3
"""V23 regression gates: source ABI, compact Hold-Tap, stock display, UF2."""
from pathlib import Path
import importlib.util
import json
import re
import struct
import subprocess
import sys
import tempfile
import unittest
import yaml

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/"scripts"))
import package_v23 as p
import install_v21 as installer

def image(n):
    return struct.pack("<II",0x2003fff0,p.APP_START+9)+b"\xa5"*(n-8)

def uf2(data):
    count=(len(data)+255)//256
    return b"".join(struct.pack("<8I",p.MAGIC[0],p.MAGIC[1],0x2000,
            p.APP_START+256*i,256,i,count,p.FAMILY)
            +data[256*i:256*(i+1)].ljust(256,b"\0")
            +b"\0"*220+struct.pack("<I",p.MAGIC[2]) for i in range(count))

DISPLAY_SYMBOLS = ("SHIELD_NICE_VIEW","ZMK_DISPLAY","DISPLAY","LVGL",
                   "NICE_VIEW_WIDGET_STATUS","ZMK_DISPLAY_STATUS_SCREEN_CUSTOM",
                   "LV_USE_CANVAS","LV_USE_IMG","LV_COLOR_DEPTH_1")

def config(profile):
    if profile=="reset":
        return "CONFIG_ZMK_SETTINGS_RESET_ON_START=y\n"
    return "CONFIG_ZMK_SPLIT=y\n"+"".join("CONFIG_"+x+"=y\n" for x in DISPLAY_SYMBOLS)

class TestV23(unittest.TestCase):
    def test_bounds_and_corruption(self):
        for n in (p.LEGACY_END-p.APP_START-1,p.LEGACY_END-p.APP_START,
                  p.LEGACY_END-p.APP_START+1,606964):
            b=image(n)
            end=p.validate(uf2(b),b)
            self.assertEqual(end<=p.LEGACY_END,n<=p.LEGACY_END-p.APP_START)
        b=image(1024);u=uf2(b)
        for offset,value in ((0,0),(8,0x2001),(12,0x25000),(12,0xEC000),
                             (16,252),(20,100),(24,5),(28,0xd663823c),(32,0),(508,0)):
            bad=bytearray(u);struct.pack_into("<I",bad,offset,value)
            with self.assertRaises(ValueError):p.validate(bad,b)
        for bad in (u[:-1],u[:512]*2+u[1024:]):
            with self.assertRaises(ValueError):p.validate(bad,b)
        self.assertEqual(p.validate(u[512:]+u[:512],b),p.APP_START+1024)
        with self.assertRaises(ValueError):p.validate(u,b[:-1]+b'x')
        b=image(p.APP_END-p.APP_START+1)
        with self.assertRaises(ValueError):p.validate(uf2(b),b)

    def test_profiles(self):
        for target in ("eyelash_corne_studio_left","eyelash_corne_right"):
            full=config("stock_display")
            p.profile_check(full,target,"stock_display")
            for symbol in DISPLAY_SYMBOLS:
                with self.assertRaises(ValueError):
                    p.profile_check(full.replace("CONFIG_"+symbol+"=y\n",""),target,"stock_display")
            for symbol in ("ZMK_SETTINGS_RESET_ON_START","ZMK_DISPLAY_BLANK_ON_IDLE","ZMK_BACKLIGHT"):
                with self.assertRaises(ValueError):
                    p.profile_check(full+"CONFIG_"+symbol+"=y\n",target,"stock_display")
        p.profile_check(config("reset"),"settings_reset_left","reset")
        for symbol in ("ZMK_BLE","ZMK_DISPLAY","LVGL"):
            with self.assertRaises(ValueError):
                p.profile_check(config("reset")+"CONFIG_"+symbol+"=y\n","settings_reset_left","reset")
        with self.assertRaises(ValueError):
            p.profile_check(config("stock_display"),"settings_reset_right","stock_display")

    def test_publication(self):
        import contextlib,io
        with tempfile.TemporaryDirectory() as td,contextlib.redirect_stdout(io.StringIO()):
            d=Path(td);build=d/"build";z=build/"zephyr";z.mkdir(parents=True)
            out=d/"artifacts";target="eyelash_corne_studio_left";commit="a"*40
            # Synthetic linker files are explicitly test fixtures, not ARM evidence.
            (z/"zmk.map").write_text("host fixture, not ARM evidence")
            (z/"zmk.elf").write_bytes(b"host fixture")
            def put(size,profile):
                b=image(size);(z/"zmk.bin").write_bytes(b);(z/"zmk.uf2").write_bytes(uf2(b))
                (z/".config").write_text(config(profile))
            big=d/"oversized-audit"
            put(606964,"stock_display")
            r=p.record(build,big,target,"stock_display",commit)
            self.assertFalse(r["legacy_uf2_compatible"])
            with self.assertRaises(ValueError):
                p.publish(build,big,out,target,"stock_display",commit)
            self.assertFalse(out.exists())
            self.assertTrue((big/"stock_display/final-linker.map").is_file())
            audit=d/"fits-audit"
            put(500000,"stock_display");p.record(build,audit,target,"stock_display",commit)
            put(500004,"stock_display")
            with self.assertRaises(ValueError):p.publish(build,audit,out,target,"stock_display",commit)
            self.assertFalse(out.exists())
            put(500000,"stock_display")
            r=p.publish(build,audit,out,target,"stock_display",commit)
            self.assertTrue(r["legacy_uf2_compatible"])
            self.assertEqual(r["method"],"UF2")
            self.assertFalse(r["hardware_tested"])
            self.assertEqual({f.name for f in out.iterdir()},{target+".uf2"})
            self.assertTrue((out/(target+".uf2")).is_file())
            self.assertTrue((audit/"stock_display/final-linker.map").is_file())
            # Reset firmware also remains a flat, clearly named UF2.
            put(100000,"reset")
            reset_audit=d/"reset-audit";reset_out=d/"reset-output"
            p.record(build,reset_audit,"settings_reset_left","reset",commit)
            p.publish(build,reset_audit,reset_out,"settings_reset_left","reset",commit)
            self.assertEqual({f.name for f in reset_out.iterdir()},{"settings_reset_left.uf2"})
            self.assertTrue((reset_out/"settings_reset_left.uf2").is_file())

    def test_release_budget(self):
        # Test exact boundary on the padded UF2 application, with the
        # actual direct-display role configurations from the previous build.
        import contextlib,io
        self.assertEqual(p.RELEASE_BUDGET,512000)
        self.assertEqual(p.LEGACY_END-p.APP_START-p.RELEASE_BUDGET,40960)
        fixtures=ROOT/"tests/fixtures/v23_direct"
        for role,target in (("left","eyelash_corne_studio_left"),
                            ("right","eyelash_corne_right")):
            with tempfile.TemporaryDirectory() as td,contextlib.redirect_stdout(io.StringIO()):
                d=Path(td);build=d/"build";z=build/"zephyr";z.mkdir(parents=True)
                (z/".config").write_bytes((fixtures/(role+".config")).read_bytes())
                (z/"zmk.map").write_text("host fixture: corne_direct.c.obj corne_direct_render.c.obj ls0xx.c.obj zmk_display_init")
                (z/"zmk.elf").write_bytes(b"host fixture, not target ARM")
                profile="direct_display";commit="b"*40
                for i,size in enumerate((456552 if role=="left" else 224924,
                                         511999,512000,512001,530000,552960,552961)):
                    b=image(size);(z/"zmk.bin").write_bytes(b)
                    (z/"zmk.uf2").write_bytes(uf2(b))
                    a=d/f"audit-{i}";out=d/f"output-{i}"
                    r=p.record(build,a,target,profile,commit)
                    padded=(size+255)//256*256
                    self.assertEqual(r["uf2_payload_bytes"],padded)
                    self.assertEqual(r["release_headroom_bytes"],512000-padded)
                    self.assertEqual(r["release_budget_compatible"],padded<=512000)
                    self.assertEqual(r["legacy_uf2_compatible"],padded<=552960)
                    if padded<=512000:
                        r=p.publish(build,a,out,target,profile,commit)
                        self.assertEqual((out/(target+".uf2")).read_bytes(),uf2(b))
                        self.assertTrue(r["release_budget_compatible"])
                    else:
                        with self.assertRaisesRegex(ValueError,
                                "500 KiB release budget" if padded<=552960 else "UF2 0.6.0 limit"):
                            p.publish(build,a,out,target,profile,commit)
                        self.assertFalse(out.exists())
                        self.assertTrue((a/profile/"final-linker.map").is_file())
    def test_native_position_guard(self):
        # Compile the actual inserted assertions with synthetic DT macros:
        # zero entries, valid 0/63, invalid 64, invalid -1, excessive count.
        source="""#include <zephyr/device.h>
struct behavior_hold_tap_config { int32_t hold_trigger_key_positions[]; };
struct active_hold_tap { const struct behavior_hold_tap_config *config; };
static struct active_hold_tap *store_hold_tap(
active_hold_taps[i].config = config;
    LOG_DBG("%d new undecided hold_tap", event.position);
#define KP_INST(n) /* stock */
DT_INST_FOREACH_STATUS_OKAY(KP_INST)
"""
        s=installer.stock_hold(source)
        self.assertIn("uint8_t hold_trigger_key_positions[64];",s)
        begin=s.index("#define CORNE_HT_CHECK_POS")
        end=s.index("#define KP_INST(n)",begin)
        guards=s[begin:end]
        with tempfile.TemporaryDirectory() as td:
            src=Path(td)/"test.c"
            for values,ok in (([],True),([0,63],True),(list(range(64)),True),
                              ([64],False),([-1],False),([0]*65,False)):
                macros="\n".join(f"#define POS_{i} ({x})" for i,x in enumerate(values))
                code=f"""
#define BUILD_ASSERT(x,msg) _Static_assert(x,msg)
#define DT_INST_PROP_LEN(n,p) {len(values)}
#define DT_PROP_BY_IDX(n,p,i) POS_##i
#define DT_INST_FOREACH_STATUS_OKAY(fn) fn(0)
#define DT_INST_FOREACH_PROP_ELEM(n,p,fn) {' '.join(f'fn(n,p,{i})' for i in range(len(values)))}
{macros}
{guards}
int main(void){{return 0;}}
"""
                src.write_text(code)
                q=subprocess.run(["cc","-std=c11","-fsyntax-only",str(src)],capture_output=True)
                self.assertEqual(q.returncode==0,ok,q.stderr.decode())

    def test_workflow(self):
        wf=yaml.safe_load((ROOT/".github/workflows/build.yml").read_text())
        self.assertEqual(wf["name"],"Build Corne V39.2")
        steps=wf["jobs"]["build"]["steps"]
        names=[x["name"] for x in steps]
        self.assertIn("Verify original nice_view hardware and direct renderer",names)
        guard=next(x["run"] for x in steps if x["name"]=="Verify original nice_view hardware and direct renderer")
        self.assertIn("8a6a2d1d29d17d1e4bdc94c243c146a39d635fdd",guard)
        self.assertIn("app/boards/shields/nice_view/nice_view.overlay",guard)
        self.assertIn("drivers/display/ls0xx.c",guard)
        self.assertIn("Record V23 real memory usage",names)
        self.assertIn("Archive V23 memory evidence",names)
        self.assertIn("Package verified legacy-compatible UF2",names)
        self.assertLess(names.index("Record V23 real memory usage"),
                        names.index("Archive V23 memory evidence"))
        self.assertLess(names.index("Archive V23 memory evidence"),
                        names.index("Package verified legacy-compatible UF2"))
        self.assertNotIn("package_v22.py",(ROOT/".github/workflows/build.yml").read_text())
        self.assertNotIn("APP_ONLY_DFU",(ROOT/".github/workflows/build.yml").read_text())
        matrix=yaml.safe_load((ROOT/"build.yaml").read_text())["include"]
        self.assertEqual({x["shield"] for x in matrix},
                         {"eyelash_corne_left nice_view","eyelash_corne_right nice_view","settings_reset"})
        self.assertEqual(len(matrix),4)
        self.assertEqual(wf["jobs"]["merge"]["needs"],"build")
        for job in wf["jobs"].values():
            for step in job["steps"]:
                if "run" in step:
                    shell=re.sub(r"\$\{\{.*?\}\}", "dummy",step["run"])
                    subprocess.run(["sh","-n"],input=shell,text=True,check=True)

if __name__=="__main__":unittest.main()
