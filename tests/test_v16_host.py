#!/usr/bin/env python3
import hashlib
import importlib.util
import json
import re
import subprocess
import tempfile
import sys
from pathlib import Path
import yaml

ROOT = Path(__file__).resolve().parents[1]
def load(name):
    spec = importlib.util.spec_from_file_location(name, ROOT/"scripts"/(name+".py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod

def test_original_sources():
    original = json.loads((ROOT/"firmware/v15-reference.json").read_text())
    if "--release-baseline" in sys.argv:
        for name, expected in original.items():
            if name == ".github/workflows/build.yml":
                continue
            if name == ".gitignore":
                current = (ROOT/name).read_bytes()
                assert current.count(b"/zmk/") == 1
                original_ignore = current.replace(b"/zmk/", b"zmk/", 1)
                assert hashlib.sha256(original_ignore).hexdigest() == expected, name
                continue
            assert hashlib.sha256((ROOT/name).read_bytes()).hexdigest() == expected, name
        print("PASS: V15 baseline verified (only workflow and root-scoped Git ignore differ)")
    subprocess.run(["python3",str(ROOT/"scripts/compose_firmware.py"),"--check"],check=True)
    subprocess.run(["sh","-n",str(ROOT/"scripts/apply_corne_patches.sh")],check=True)
    print("PASS: generated sources equal ordered fragments; patch pipeline shell syntax valid")

def test_accessors():
    body = (ROOT/"dya/keymap_read_accessors.inc").read_text()
    prelude = r"""
#include <stdint.h>
#include <stddef.h>
#include <errno.h>
#include <assert.h>
#include <string.h>
#define ZMK_KEYMAP_LEN 40
#define ZMK_KEYMAP_LAYERS_LEN 3
#define PENDING_ARRAY_SIZE 5
typedef uint8_t zmk_keymap_layer_id_t;
struct zmk_behavior_binding { uint32_t param1; uint32_t param2; };
static const struct zmk_behavior_binding zmk_stock_keymap[3][40] = {
    [1][18] = {123,456}, [2][33] = {222,333}
};
static uint8_t zmk_keymap_layer_pending_changes[3][5];
static uint32_t map[40];
static int map_len=40;
static int null_map=0;
static int zmk_physical_layouts_get_selected_to_stock_position_map(const uint32_t **out) {
    *out=null_map?NULL:map; return map_len;
}
"""
    checks = r"""
int main(void) {
    for (int i=0;i<40;i++)map[i]=(uint32_t)i;
    map[0]=18;map[1]=33;map[2]=UINT32_MAX;
    assert(zmk_stock_keymap_get_layer_binding_at_idx(1,0)->param1==123);
    assert(zmk_stock_keymap_get_layer_binding_at_idx(2,1)->param2==333);
    zmk_keymap_layer_pending_changes[1][18/8] |= 1 << (18%8);
    zmk_keymap_layer_pending_changes[2][33/8] |= 1 << (33%8);
    uint8_t before[3][5]; memcpy(before,zmk_keymap_layer_pending_changes,sizeof before);
    assert(zmk_keymap_layer_binding_at_idx_is_pending(1,0)==1);
    assert(zmk_keymap_layer_binding_at_idx_is_pending(2,1)==1);
    assert(zmk_keymap_layer_binding_at_idx_is_pending(2,0)==0);
    assert(zmk_keymap_layer_binding_at_idx_is_pending(1,1)==0);
    assert(zmk_keymap_layer_binding_at_idx_is_pending(1,2)==-EINVAL);
    assert(zmk_stock_keymap_get_layer_binding_at_idx(1,2)==NULL);
    assert(zmk_stock_keymap_get_layer_binding_at_idx(3,0)==NULL);
    assert(zmk_keymap_layer_binding_at_idx_is_pending(3,0)==-EINVAL);
    assert(zmk_keymap_layer_binding_at_idx_is_pending(0,40)==-EINVAL);
    assert(zmk_keymap_layer_binding_at_idx_is_pending(0,65535)==-EINVAL);
    map_len=1;assert(zmk_stock_keymap_get_layer_binding_at_idx(2,1)==NULL);
    map_len=-EIO;assert(zmk_keymap_layer_binding_at_idx_is_pending(0,0)==-EIO);
    map_len=40;null_map=1;assert(zmk_stock_keymap_get_layer_binding_at_idx(0,0)==NULL);
    assert(memcmp(before,zmk_keymap_layer_pending_changes,sizeof before)==0);
    return 0;
}
"""
    with tempfile.TemporaryDirectory() as tmp:
        src=Path(tmp)/"test.c"; exe=Path(tmp)/"test"
        src.write_text(prelude+body+checks)
        subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror",str(src),"-o",str(exe)],check=True)
        subprocess.run([str(exe)],check=True)
    print("PASS: actual DYA getter code, selected-to-stock mapping, pending bits, invalid IDs, no writes")

def test_contract_and_insertion():
    dya=load("prepare_dya")
    schema=(ROOT/"dya/fast_keymap_client.proto").read_text()
    assert dya.proto_contract(schema)==dya.proto_contract("//comment\n"+schema)
    assert dya.proto_contract(schema)!=dya.proto_contract(schema.replace("bool get_snapshot = 1;","bool get_snapshot = 99;"))
    assert dya.proto_contract(schema)!=dya.proto_contract(schema.replace("uint32 def_fp = 2;","uint64 def_fp = 2;"))
    assert dya.proto_contract(schema)!=dya.proto_contract(schema.replace("bool get_pending = 10;",""))
    assert dya.studio_path("app/src/studio/rpc.c")
    assert dya.studio_path("app/include/zmk/studio/custom.h")
    for f in ["app/src/activity.c","app/src/ble.c","app/src/battery.c","app/src/rgb_underglow.c",
              "app/src/split/bluetooth/central.c","app/Kconfig","app/src/keymap.c"]:
        assert not dya.studio_path(f), f
    with tempfile.TemporaryDirectory() as tmp:
        base=Path(tmp)
        c=base/"app/src/keymap.c"; h=base/"app/include/zmk/keymap.h"
        c.parent.mkdir(parents=True);h.parent.mkdir(parents=True)
        before=b"KEYMAP_VAR(zmk_stock_keymap, const, 0)\nstatic uint8_t zmk_keymap_layer_pending_changes[ZMK_KEYMAP_LAYERS_LEN][PENDING_ARRAY_SIZE];\n\nint zmk_keymap_set_layer_binding_at_idx(void){}\nstatic uint8_t zmk_keymap_layer_pending_changes[ZMK_KEYMAP_LAYERS_LEN][PENDING_ARRAY_SIZE];\n"
        c.write_bytes(before); h.write_text("int zmk_keymap_set_layer_binding_at_idx(void);\n")
        dya.insert_accessors(base)
        assert c.read_bytes().count(b"CORNE_DYA_READ_ONLY_ACCESSORS_V16")==1
        assert b"int zmk_keymap_layer_binding_at_idx_is_pending" in h.read_bytes()
        assert c.read_bytes().replace((ROOT/"dya/keymap_read_accessors.inc").read_bytes(),b"\n",1)==before
        try: dya.insert_accessors(base)
        except RuntimeError: pass
        else: raise AssertionError("Duplicate accessor installation accepted")
    print("PASS: actual source insertion; rejects duplicates, modified protobuf contracts and unrelated paths")

def test_donor_scope():
    dya=load("prepare_dya")
    observed = [
        "app/include/zmk/ble.h", "app/include/zmk/event_manager.h",
        "app/include/zmk/split/bluetooth/uuid.h", "app/include/zmk/split/central.h",
        "app/include/zmk/split/transport/types.h", "app/src/ble.c",
        "app/src/event_manager.c", "app/src/split/Kconfig",
        "app/src/split/bluetooth/central.c", "app/src/split/bluetooth/service.c",
        "app/src/split/central.c",
    ]
    wanted = ["app/CMakeLists.txt", "app/src/studio/custom_subsystem.c",
              "app/src/studio/Kconfig", "app/include/zmk/studio/custom.h"]
    protected = observed+["app/src/studio/core.c","app/src/studio/gatt_rpc_transport.c",
                          "app/src/studio/uart_rpc_transport.c"]
    selected, ignored, unknown = dya.classify_donor_paths(wanted+protected)
    assert selected == wanted and ignored == protected and not unknown
    assert all(not dya.studio_path(n) for n in protected)
    assert dya.classify_donor_paths(["app/src/activity.c"])[2]==["app/src/activity.c"]
    stock = """if ZMK_STUDIO
if ZMK_STUDIO_RPC
config ZMK_STUDIO_RPC_TX_BUF_SIZE
    int "TX"
    default 64

endif

endif
"""
    custom = """config ZMK_STUDIO_RPC_CUSTOM_SUBSYSTEM_PRINT_LIST_ON_START
    bool "Print"
    default n

config ZMK_STUDIO_RPC_CUSTOM_SUBSYSTEM_IDENTIFIER_MAX_LEN
    int "Identifier"
    default 32

config ZMK_STUDIO_RPC_CUSTOM_SUBSYSTEM_REQUEST_PAYLOAD_MAX_BYTES
    int "Payload"
    default 25
"""
    donor = """if ZMK_STUDIO
config ZMK_STUDIO_LOCK_BLE_DIRECT_ADVERTISING_ON_UNLOCK
    bool "Directed advertising"
    default y
if ZMK_STUDIO_RPC
"""+custom+"\nendif\n\nendif\n"
    result=dya.merge_custom_kconfig(stock,donor)
    assert "DIRECT_ADVERTISING" not in result
    assert result.replace(custom.rstrip().replace("\n\nconfig", "\nconfig")+"\n\n","")==stock
    try:
        dya.merge_custom_kconfig(stock,donor.replace("default 25","select OTHER_FEATURE"))
    except RuntimeError: pass
    else: raise AssertionError("Unexpected Kconfig directive accepted")
    print("PASS: all 11 logged donor changes excluded; stock Studio BLE/lock kept; custom options only")


def test_zephyr35_behavior_labels():
    """Patch and compile the complete audited alias translation unit on host."""
    import ast
    import io
    from types import SimpleNamespace
    dya = load("prepare_dya")
    fixture = ROOT/"tests/fixtures/v16_3_audit"
    generator = (fixture/"gen_defines.py").read_bytes()
    alias = (fixture/"behavior_alias.c").read_bytes()
    assert dya.digest(generator) == dya.ZEPHYR35_LABEL_GENERATOR_SHA256
    assert dya.digest(alias) == dya.FAST_ALIAS_SOURCE_SHA256

    def write(path, data):
        path.parent.mkdir(parents=True, exist_ok=True)
        if isinstance(data, bytes):
            path.write_bytes(data)
        else:
            path.write_text(data)

    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        gen = root/"zephyr/scripts/dts/gen_defines.py"
        fast = root/"fast"
        src = fast/"src/behavior_alias.c"
        audit = root/"audit"
        audit.mkdir()
        write(gen, generator)
        write(src, alias)
        write(src.with_suffix(".h"), (fixture/"behavior_alias.h").read_bytes())
        result = dya.adapt_behavior_aliases(root, fast, audit)
        assert result["node_scopes"] == ["/behaviors", "/macros"]
        assert result["generator_before"] != result["generator_after"]
        assert result["alias_before"] != result["alias_after"]
        assert (audit/"zephyr35-fast-keymap-labels.patch").is_file()

        # Execute the actual generator functions from the uploaded Zephyr
        # file; only the EDT node data and output stream are host fixtures.
        functions = {"write_idents_and_existence", "str2ident", "quote_str",
                     "escape", "out_comment", "out_dt_define", "out_define"}
        parsed = ast.parse(gen.read_text())
        selected = [node for node in parsed.body
                    if isinstance(node, ast.FunctionDef) and node.name in functions]
        assert {node.name for node in selected} == functions
        stream = io.StringIO()
        scope = {"header_file": stream, "re": re}
        exec(compile(ast.Module(body=selected,type_ignores=[]),str(gen),"exec"),scope)
        def node(group, name, labels):
            path = "N_S_" + group + "_S_" + name
            return SimpleNamespace(aliases=[],compats=[],labels=labels,
                z_path_id=path, parent=SimpleNamespace(path="/"+group))
        for group,name,labels in [
            ("behaviors","key_press",["kp","key_press"]),
            ("behaviors","custom",["MixedCase","second"]),
            ("behaviors","unlabelled",[]),
            ("macros","custom_macro",["macroAlias","macroSecond"]),
            ("macros","unnamed_macro",[]),
            ("soc","outside",["outside"]),
        ]:
            scope["write_idents_and_existence"](node(group,name,labels))
        generated = stream.getvalue()
        expected = {
            "DT_N_S_behaviors_S_key_press_CORNE_DYA_FIRST_LABEL": '"kp"',
            "DT_N_S_behaviors_S_custom_CORNE_DYA_FIRST_LABEL": '"MixedCase"',
            "DT_N_S_behaviors_S_unlabelled_CORNE_DYA_FIRST_LABEL": "NULL",
            "DT_N_S_macros_S_custom_macro_CORNE_DYA_FIRST_LABEL": '"macroAlias"',
            "DT_N_S_macros_S_unnamed_macro_CORNE_DYA_FIRST_LABEL": "NULL",
        }
        labels = {}
        for line in generated.splitlines():
            if line.startswith("#define ") and "_CORNE_DYA_FIRST_LABEL " in line:
                _, name, value = line.split(maxsplit=2)
                labels[name] = value
        assert labels == expected, labels

        # Use the exact Zephyr macros where available. The generated child
        # lists model actual Zephyr expansion; the runtime headers are stubs.
        header = (fixture/"devicetree.h").read_text()
        cat = re.search(r"(?m)^#define DT_CAT\(a1, a2\).*$", header).group(0)
        children = re.search(r"(?m)^#define DT_FOREACH_CHILD_STATUS_OKAY\(node_id, fn\) [\\]\n[^\n]+", header).group(0)
        inc = root/"include"
        write(inc/"zephyr/devicetree.h", "#pragma once\n"+cat+"\n"+children+"\n"+r"""
#define DT_PATH(n) DT_CAT(DT_N_S_,n)
#define DT_NODE_EXISTS(n) DT_CAT(n,_EXISTS)
#define DT_N_S_macros_EXISTS HAS_MACROS
#define DT_N_S_behaviors_FOREACH_CHILD_STATUS_OKAY(fn) \
    fn(DT_N_S_behaviors_S_key_press) \
    fn(DT_N_S_behaviors_S_custom) \
    fn(DT_N_S_behaviors_S_unlabelled)
#define DT_N_S_macros_FOREACH_CHILD_STATUS_OKAY(fn) \
    fn(DT_N_S_macros_S_custom_macro) fn(DT_N_S_macros_S_unnamed_macro)
#define DT_N_S_behaviors_S_key_press_NAME "key_press"
#define DT_N_S_behaviors_S_custom_NAME "custom"
#define DT_N_S_behaviors_S_unlabelled_NAME "unlabelled"
#define DT_N_S_macros_S_custom_macro_NAME "custom_macro"
#define DT_N_S_macros_S_unnamed_macro_NAME "unnamed_macro"
"""+generated)
        write(inc/"zephyr/device.h",r"""
#pragma once
struct device { const char *name; };
#define DEVICE_DT_NAME(node) DT_CAT(node,_NAME)
""")
        write(inc/"zephyr/sys/util.h",r"""
#pragma once
#include <stddef.h>
#include <stdint.h>
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define IS_ENABLED(x) (x)
#define CONFIG_ZMK_BEHAVIOR_METADATA 1
""")
        write(inc/"zephyr/sys/crc.h",r"""
#pragma once
#include <stddef.h>
#include <stdint.h>
static inline uint32_t crc32_ieee(const uint8_t *buf, size_t len) {
    uint32_t crc=~(uint32_t)0;
    for (size_t n=0;n<len;n++) {
        crc^=buf[n];
        for (int bit=0;bit<8;bit++)
            crc=(crc>>1)^((crc&1)?0xedb88320U:0U);
    }
    return ~crc;
}
""")
        write(inc/"drivers/behavior.h",r"""
#pragma once
#include <stddef.h>
#include <zephyr/device.h>
struct zmk_behavior_ref {
    const struct device *device;
    struct { const char *display_name; } metadata;
};
extern const struct zmk_behavior_ref refs[];
extern const size_t ref_count;
#define STRUCT_SECTION_FOREACH(type,item) \
    for (const struct type *item=refs;item<refs+ref_count;item++)
""")
        write(inc/"zmk/behavior.h","#pragma once\n#include <drivers/behavior.h>\n")
        main=root/"test.c"
        write(main,r"""
#include <assert.h>
#include <string.h>
#include <stddef.h>
#include <drivers/behavior.h>
#include "behavior_alias.h"
static const struct device kp={"key_press"}, custom={"custom"},
    unnamed={"unlabelled"}, macro={"custom_macro"}, blankmacro={"unnamed_macro"},
    outside={"outside"}, no_name={NULL};
const struct zmk_behavior_ref refs[]={{&kp,{"Key press"}},{&custom,{NULL}}};
const size_t ref_count=sizeof(refs)/sizeof(refs[0]);
int main(void) {
    assert(strcmp(fk_behavior_alias(&kp),"kp")==0);
    assert(strcmp(fk_behavior_alias(&custom),"MixedCase")==0);
    assert(fk_behavior_alias(&unnamed)==NULL);
    assert(strcmp(fk_behavior_served_alias(&unnamed),"unlabelled")==0);
#if HAS_MACROS
    assert(strcmp(fk_behavior_alias(&macro),"macroAlias")==0);
#else
    assert(fk_behavior_alias(&macro)==NULL);
    assert(strcmp(fk_behavior_served_alias(&macro),"custom_macro")==0);
#endif
    assert(fk_behavior_alias(&blankmacro)==NULL);
    assert(strcmp(fk_behavior_served_alias(&blankmacro),"unnamed_macro")==0);
    assert(fk_behavior_alias(&outside)==NULL);
    assert(fk_behavior_alias(NULL)==NULL);
    assert(fk_behavior_alias(&no_name)==NULL);
    assert(fk_behavior_served_alias(NULL)==NULL);
    assert(strcmp(fk_behavior_display_name(&kp),"Key press")==0);
    assert(strcmp(fk_behavior_display_name(&custom),"custom")==0);
    assert(strcmp(fk_behavior_display_name(NULL),"")==0);
    assert(fk_behavior_is_standard(&kp));
    assert(!fk_behavior_is_standard(&custom));
    assert(!fk_behavior_is_standard(&no_name));
    return 0;
}
""")
        for macros in (0,1):
            exe=root/f"test-{macros}"
            subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror",
                            "-I",str(inc),"-I",str(src.parent),
                            f"-DHAS_MACROS={macros}",str(src),str(main),"-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)

        # Reject both double installation and unreviewed changes, without
        # mutating either input file before rejecting.
        for bad_gen,bad_alias in [
            (gen.read_bytes(),src.read_bytes()),
            (generator+b"\n# changed\n",alias),
            (generator,alias+b"\n/* changed */\n"),
        ]:
            gen.write_bytes(bad_gen)
            src.write_bytes(bad_alias)
            try:
                dya.adapt_behavior_aliases(root,fast,audit)
            except RuntimeError:
                pass
            else:
                raise AssertionError("Unreviewed source accepted")
            assert gen.read_bytes()==bad_gen and src.read_bytes()==bad_alias
    print("PASS: audited full alias C source compiled and run with/without /macros; actual Zephyr generator; exact input guards")

def test_profiles():
    stock=yaml.safe_load((ROOT/"config/west.yml").read_text())["manifest"]
    dya=yaml.safe_load((ROOT/"config/west-dya.yml").read_text())["manifest"]
    assert stock["projects"]==dya["projects"][-2:]
    modules=json.loads((ROOT/"dya/v18/modules.json").read_text())
    assert [p["name"] for p in dya["projects"][2:-2]]==[m["module"] for m in modules]
    assert all("import" not in p for p in dya["projects"][:-2])
    # V18.5 pins the exact Default Layer commit from the successful contract
    # check in the V18.4 audit, not the moving codex/custom-rpc-rewrite branch.
    audited=json.loads((ROOT/"dya/v18_5/manifest.json").read_text())["modules"]
    assert next(p for p in dya["projects"] if p["name"]=="zmk-feature-default-layer")["revision"]==audited["zmk-feature-default-layer"]
    assert all(next(p for p in dya["projects"] if p["name"]==name)["revision"]==revision
               for name,revision in audited.items())
    assert stock["projects"][0]["revision"]=="v0.3.0"
    assert stock["projects"][1]["revision"]=="a8674a9"
    wf=yaml.safe_load((ROOT/".github/workflows/build.yml").read_text())
    assert wf[True]["workflow_dispatch"] is None
    steps=wf["jobs"]["build"]["steps"]
    candidate=next(s for s in steps if s["name"].startswith("Prepare DYA"))
    assert candidate["if"]=="${{ contains(matrix.shield, 'eyelash_corne_left') }}"
    assert candidate["env"]["DYA_RPC_REF"]=="35bb5dafecd5931c432c74e1b630cf12097671e4"
    assert steps.index(candidate)>next(i for i,s in enumerate(steps) if s["name"]=="Install integrated Corne sources and hardware fixes")
    assert next(s for s in steps if s["name"]=="Cache west modules")["if"]=="${{ !contains(matrix.shield, 'eyelash_corne_left') }}"
    assert wf["jobs"]["merge"]["steps"][0]["with"]["name"]=="firmware"
    config=(ROOT/"dya/studio.conf").read_text()
    names=re.findall(r'display-name\s*=\s*"([^"]*)"', (ROOT/"config/eyelash_corne.keymap").read_text())
    assert names and max(len(n.encode()) for n in names)<32
    assert "CONFIG_ZMK_KEYMAP_LAYER_NAME_MAX_LEN=32" in config
    print("PASS: one build, exact donor, DYA central, unchanged right/reset base, layer-name buffer")

def test_final_linker_map_name():
    import os
    workflow = yaml.safe_load((ROOT/".github/workflows/build.yml").read_text())
    step = next(s for s in workflow["jobs"]["build"]["steps"]
                if s["name"] == "Verify DYA candidate compiled with all required options")
    script = step["run"]
    required = re.search(r"for option in (.*?)\s*; do", script).group(1).split()
    with tempfile.TemporaryDirectory() as tmp:
        build = Path(tmp)/"build"
        zephyr = build/"zephyr"
        zephyr.mkdir(parents=True)
        (Path(tmp)/"build-dya-audit").mkdir()
        (zephyr/".config").write_text("\n".join(required)+"\n")
        header = zephyr/"include/generated/devicetree_generated.h"
        header.parent.mkdir(parents=True)
        header.write_text('#define DT_N_S_behaviors_S_key_press_CORNE_DYA_FIRST_LABEL "kp"\n')
        # Fixture output files, not firmware binaries.
        (zephyr/"zmk.elf").write_bytes(b"fixture ELF")
        (zephyr/"zmk.uf2").write_bytes(b"fixture UF2")
        (build/"build.ninja").write_text("LINK_FLAGS = -Wl,--wrap=bt_gatt_check_perm\n")
        def run():
            return subprocess.run(["sh", "-e", "-c", script],
                env={**os.environ,"BUILD_DIR":str(build)},capture_output=True,text=True)
        for name in ("zmk.map","zephyr_final.map","zephyr.map"):
            for f in zephyr.glob("*.map"): f.unlink()
            (zephyr/name).write_text(" .text.fast_keymap_rpc_handle_request\nzmk_rpc_custom_subsystem_cormoran_rsr\nzmk_rpc_custom_subsystem_cormoran_ble\nzmk_rpc_custom_subsystem_cormoran_custom_settings\nzmk_rpc_custom_subsystem_cormoran__runtime_macro\nzmk_rpc_custom_subsystem_cormoran__runtime_combo\nzmk_rpc_custom_subsystem_cormoran__runtime_tapdance\nzmk_rpc_custom_subsystem_cormoran__os_detection\n__wrap_bt_gatt_check_perm\nbt_gatt_check_perm\nzmk_rpc_custom_subsystem_cormoran__default_layer\nzmk_rpc_custom_subsystem_zmk__settings\nzmk_rpc_custom_subsystem_zmk__device_info\nzmk_rpc_custom_subsystem_corne__v21\n")
            result = run()
            assert result.returncode == 0, result.stdout + result.stderr
        # New wrapper must be both linked and enabled; permission-function
        # name must be distinct from its __wrap symbol.
        ninja=build/"build.ninja"
        link_flags=ninja.read_text()
        ninja.write_text("LINK_FLAGS =")
        assert run().returncode != 0
        ninja.write_text(link_flags)
        map_path=zephyr/"zephyr.map"
        final_map=map_path.read_text()
        map_path.write_text(final_map.replace("\nbt_gatt_check_perm\n","\n"))
        assert run().returncode != 0
        map_path.write_text(final_map.replace("\nzmk_rpc_custom_subsystem_corne__v21\n","\n"))
        assert run().returncode != 0
        map_path.write_text(final_map)
        for f in zephyr.glob("*.map"): f.unlink()
        (zephyr/"zephyr_pre0.map").write_text("fast_keymap")
        assert run().returncode != 0
        (zephyr/"zmk.map").write_text("unrelated module")
        assert run().returncode != 0
        (zephyr/"zmk.map").write_text("fast_keymap\nzmk_rpc_custom_subsystem_cormoran_rsr\nzmk_rpc_custom_subsystem_cormoran_ble\nzmk_rpc_custom_subsystem_cormoran_custom_settings\nzmk_rpc_custom_subsystem_cormoran__runtime_macro\nzmk_rpc_custom_subsystem_cormoran__runtime_combo\nzmk_rpc_custom_subsystem_cormoran__runtime_tapdance\nzmk_rpc_custom_subsystem_cormoran__os_detection\n__wrap_bt_gatt_check_perm\nbt_gatt_check_perm\nzmk_rpc_custom_subsystem_cormoran__default_layer\nzmk_rpc_custom_subsystem_zmk__settings\nzmk_rpc_custom_subsystem_zmk__device_info\nzmk_rpc_custom_subsystem_corne__v21\n")
        (zephyr/"zmk.uf2").unlink()
        assert run().returncode != 0
        (zephyr/"zmk.uf2").write_bytes(b"fixture UF2")
        (zephyr/".config").write_text("\n".join(required[1:])+"\n")
        assert run().returncode != 0
    print("PASS: actual workflow verification accepts final linker map names and rejects missing outputs/options")

if __name__ == "__main__":
    test_original_sources()
    test_accessors()
    test_contract_and_insertion()
    test_donor_scope()
    test_zephyr35_behavior_labels()
    test_profiles()
    test_final_linker_map_name()
