#!/usr/bin/env python3
import hashlib
import importlib.util
import json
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
            assert hashlib.sha256((ROOT/name).read_bytes()).hexdigest() == expected, name
        print("PASS: V16 release baseline compared to every original V15 file")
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
    from types import SimpleNamespace
    dya = load("prepare_dya")
    generator = """def write_idents_and_existence(node):
    idents = []
    # Node labels
    idents.extend(f"N_NODELABEL_{str2ident(label)}" for label in node.labels)
    for ident in idents:
        out_dt_define(ident, "DT_" + node.z_path_id)
"""
    alias = r"""#define FK_ALIAS_FIRST_LABEL_OR_NULL(node_id) \
    COND_CODE_0(DT_NUM_NODELABELS(node_id), (NULL), \
        (GET_ARG_N(1, DT_FOREACH_NODELABEL(node_id, DT_NODELABEL_STRING_ARRAY_ENTRY_INTERNAL))))
#define FK_ALIAS_TABLE_ENTRY(node_id) \
    {DEVICE_DT_NAME(node_id), FK_ALIAS_FIRST_LABEL_OR_NULL(node_id)},
"""
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        gen = root/"zephyr/scripts/dts/gen_defines.py"
        fast = root/"fast"
        src = fast/"src/behavior_alias.c"
        audit = root/"audit"
        gen.parent.mkdir(parents=True)
        src.parent.mkdir(parents=True)
        audit.mkdir()
        gen.write_text(generator)
        src.write_text(alias)
        result = dya.adapt_behavior_aliases(root, fast, audit)
        assert result["generator_before"] != result["generator_after"]
        assert result["alias_before"] != result["alias_after"]
        assert (audit/"zephyr35-fast-keymap-labels.patch").is_file()
        # Execute the actual changed generator function with EDT-like nodes.
        definitions = []
        scope = {"str2ident": str.lower, "escape": lambda s: s,
                 "out_dt_define": lambda name, value: definitions.append((name, value))}
        exec(compile(gen.read_text(), str(gen), "exec"), scope)
        parent = SimpleNamespace(path="/behaviors")
        for key, labels, par in [
            ("key_press", ["kp", "key_press"], parent),
            ("custom", ["MixedCase", "second"], parent),
            ("unlabelled", [], parent),
            ("outside", ["elsewhere"], SimpleNamespace(path="/soc")),
        ]:
            scope["write_idents_and_existence"](SimpleNamespace(
                z_path_id="N_S_behaviors_S_"+key, labels=labels, parent=par))
        expected = [
            ("N_S_behaviors_S_key_press_CORNE_DYA_FIRST_LABEL", '"kp"'),
            ("N_S_behaviors_S_custom_CORNE_DYA_FIRST_LABEL", '"MixedCase"'),
            ("N_S_behaviors_S_unlabelled_CORNE_DYA_FIRST_LABEL", "NULL"),
        ]
        assert [d for d in definitions if d[0].endswith("_CORNE_DYA_FIRST_LABEL")] == expected
        # Compile the actual replacement macro using generated constants.
        c = root/"test.c"
        exe = root/"test"
        c.write_text(
            "#include <stddef.h>\n#include <string.h>\n#include <assert.h>\n"
            "#define DT_CAT(a,b) a ## b\n#define DEVICE_DT_NAME(node) #node\n"
            + "\n".join("#define DT_"+key+" "+value for key,value in expected)
            + "\n" + src.read_text()
            + """\nstatic const struct {const char *name; const char *alias;} rows[] = {
    FK_ALIAS_TABLE_ENTRY(DT_N_S_behaviors_S_key_press)
    FK_ALIAS_TABLE_ENTRY(DT_N_S_behaviors_S_custom)
    FK_ALIAS_TABLE_ENTRY(DT_N_S_behaviors_S_unlabelled)
};
int main(void) {
    assert(strcmp(rows[0].alias,"kp")==0);
    assert(strcmp(rows[1].alias,"MixedCase")==0);
    assert(rows[2].alias==NULL);
    return 0;
}
""")
        subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror",str(c),"-o",str(exe)],check=True)
        subprocess.run([str(exe)],check=True)
        # Do not silently patch a different generator or unknown macro.
        try: dya.adapt_behavior_aliases(root, fast, audit)
        except RuntimeError: pass
        else: raise AssertionError("Duplicate patch accepted")
        gen.write_text(generator.replace("idents.extend", "other.extend"))
        src.write_text(alias)
        try: dya.adapt_behavior_aliases(root, fast, audit)
        except RuntimeError: pass
        else: raise AssertionError("Unexpected generator accepted")
        assert src.read_text() == alias
    print("PASS: Zephyr 3.5 label generator, original label order/case, empty label, C compilation, scope and guards")

def test_profiles():
    stock=yaml.safe_load((ROOT/"config/west.yml").read_text())["manifest"]
    dya=yaml.safe_load((ROOT/"config/west-dya.yml").read_text())["manifest"]
    assert stock["projects"]==dya["projects"][2:]
    assert stock["projects"][0]["revision"]=="v0.3.0"
    assert stock["projects"][1]["revision"]=="a8674a9"
    wf=yaml.safe_load((ROOT/".github/workflows/build.yml").read_text())
    steps=wf["jobs"]["build"]["steps"]
    candidate=next(s for s in steps if s["name"].startswith("Prepare experimental DYA"))
    assert candidate["if"]=="${{ matrix.profile == 'dya' }}"
    assert steps.index(candidate)>next(i for i,s in enumerate(steps) if s["name"]=="Apply verified V15 hardware patches")
    assert next(s for s in steps if s["name"]=="Cache west modules")["if"]=="${{ matrix.profile == 'stock' }}"
    assert "firmware-v16-dya-test" in (ROOT/".github/workflows/build.yml").read_text()
    config=(ROOT/"dya/studio.conf").read_text()
    names=__import__("re").findall(r'display-name\s*=\s*"([^"]*)"', (ROOT/"config/eyelash_corne.keymap").read_text())
    assert names and max(len(n.encode()) for n in names)<32
    assert "CONFIG_ZMK_KEYMAP_LAYER_NAME_MAX_LEN=32" in config
    print("PASS: stock manifest pinned, DYA isolated to central candidate, layer-name buffer validated")

if __name__ == "__main__":
    test_original_sources()
    test_accessors()
    test_contract_and_insertion()
    test_donor_scope()
    test_zephyr35_behavior_labels()
    test_profiles()
