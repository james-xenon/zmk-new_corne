#!/usr/bin/env python3
# Focused V18.5 host tests; these are not a complete ARM build.
import importlib.util
import re
import subprocess
import tempfile
import zipfile
import sys
import yaml
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OVERLAY = ROOT / "dya/v18_5"

def function(text, name):
    pattern = re.compile(r"(?m)^(?:static\s+)?(?:inline\s+)?[A-Za-z_]\w*(?:[ \t]+[A-Za-z_]\w*)*[ \t]+" +
                         re.escape(name) + r"\s*\([^;{}]*\)\s*\{")
    found = list(pattern.finditer(text))
    assert len(found) == 1, (name, len(found))
    m = found[0]
    depth = 0
    for i in range(m.end()-1, len(text)):
        if text[i] == "{": depth += 1
        elif text[i] == "}":
            depth -= 1
            if not depth: return text[m.start():i+1] + "\n"
    raise AssertionError(name)

def compile_run(label, code, extra=None, link_flags=()):
    with tempfile.TemporaryDirectory() as tmp:
        src = Path(tmp)/"test.c"
        exe = Path(tmp)/"test"
        src.write_text(code)
        sources=[str(src)]
        if extra is not None:
            extra_path=Path(tmp)/"real_gatt.c"
            extra_path.write_text(extra)
            sources.append(str(extra_path))
        subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror",
                        "-Wno-unused-parameter","-Wno-unused-variable",
                        "-Wno-unused-but-set-variable",
                        *sources,*link_flags,"-o",str(exe)],check=True)
        subprocess.run([str(exe)],check=True)
    print("PASS:",label)

def main():
    sys.path.insert(0,str(ROOT/"scripts"))
    import port_v18_5 as installer
    import install_v18 as baseline
    data = installer.manifest()
    assert len(data["modules"]) == 6 and len(data["files"]) == 9
    modules={m["name"]:m["revision"] for m in yaml.safe_load(
        (ROOT/"config/west-dya.yml").read_text())["manifest"]["projects"]}
    for name, revision in data["modules"].items():
        assert modules[name]==revision
    with tempfile.TemporaryDirectory() as td, zipfile.ZipFile(
            ROOT/"tests/fixtures/v18_5_preimages.zip") as audit:
        base=Path(td)
        pending={}
        for row in data["files"]:
            target=row["target"]
            dest=base/target
            dest.parent.mkdir(parents=True,exist_ok=True)
            audited=audit.read(target)
            assert installer.digest(audited)==row["before_sha256_lf"]
            assert installer.digest((OVERLAY/row["file"]).read_bytes())==row["after_sha256_lf"]
            if "original/"+target in audit.namelist():
                # Actual original source before the existing V18.2 port.
                old=audit.read("original/"+target)
                dest.write_bytes(old)
                updated,counts=baseline.port_default_layer_source(old.decode())
                assert updated.encode()==audited
                pending[dest]=updated.encode()
            else:
                # Model the Windows checkout by using CRLF for other inputs.
                dest.write_bytes(audited.replace(b"\n",b"\r\n"))
        snapshot={p:p.read_bytes() for p in base.rglob("*") if p.is_file()}
        edits=installer.plan_files(base,pending,data)
        assert len(edits)==9
        assert all(p.read_bytes()==content for p,content in snapshot.items())
        changed=base/data["files"][-1]["target"]
        changed.write_bytes(changed.read_bytes()+b"\n# drift\n")
        try:
            installer.plan_files(base,pending,data)
        except RuntimeError as exc:
            assert "audited preimage mismatch" in str(exc)
        else:
            raise AssertionError("Unaudited source accepted")
        changed.write_bytes(snapshot[changed])
        for dest,new in edits.items():
            dest.write_bytes(new)
        for row in data["files"]:
            assert installer.digest((base/row["target"]).read_bytes())==row["after_sha256_lf"]
    # Assert the actual workflow still uses the existing installer for both
    # halves, and that the runtime BLE compatibility step is central-only.
    workflow=yaml.safe_load((ROOT/".github/workflows/build.yml").read_text())
    steps=workflow["jobs"]["build"]["steps"]
    step=next(s for s in steps if s["name"]=="Install DYA runtime features and verify integrated sources")
    assert "scripts/install_v18.py" in step["run"]
    assert "apply_v18_5" not in step["run"]
    assert len(yaml.safe_load((ROOT/"build.yaml").read_text())["include"])==4
    print("PASS: exact V18.4 audit inputs, original Default Layer API port, CRLF, pinned manifest and no partial writes")
    header=(OVERLAY/"default_layer.h").read_text()
    handler=(OVERLAY/"default_layer_handler.c").read_text()
    core=(OVERLAY/"default_layer.c").read_text()
    prefix=r'''
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <assert.h>
#define ZMK_ENDPOINT_USB_COUNT 1
#define ZMK_ENDPOINT_COUNT 6
#define CORNE_DYA_ENDPOINT_NONE_COUNT 1U
#define CORNE_DYA_ENDPOINT_COUNT (ZMK_ENDPOINT_COUNT + CORNE_DYA_ENDPOINT_NONE_COUNT)
#define ZMK_DEFAULT_LAYER_UNSET (-1)
#define ZMK_DEFAULT_LAYER_OS_DETECTION (-2)
#define ZMK_ENDPOINT_STR_LEN 10
#define CONFIG_ZMK_DEFAULT_LAYER_MIN_INDEX 0
#define CONFIG_ZMK_DEFAULT_LAYER_MAX_INDEX 1
#define ZMK_KEYMAP_LAYERS_LEN 5
#define ZMK_KEYMAP_LAYER_ID_INVAL UINT8_MAX
#define CONFIG_ZMK_DEFAULT_LAYER_OS_DETECTION 1
#define IS_ENABLED(x) (x)
#define LOG_INF(...) ((void)0)
#define LOG_WRN(...) ((void)0)
typedef uint8_t zmk_keymap_layer_id_t;
enum zmk_transport { ZMK_TRANSPORT_USB, ZMK_TRANSPORT_BLE };
struct zmk_endpoint_instance { enum zmk_transport transport; struct {uint8_t profile_index;} ble; };
static int zmk_endpoint_instance_to_index(struct zmk_endpoint_instance ep) {
    return ep.transport==ZMK_TRANSPORT_USB ? 0 : 1+ep.ble.profile_index;
}
static struct zmk_endpoint_instance zmk_endpoints_selected(void) {
    return (struct zmk_endpoint_instance){.transport=ZMK_TRANSPORT_USB};
}
static int zmk_endpoint_instance_to_str(struct zmk_endpoint_instance ep,char *s,size_t len) {
    if(len) *s=0;
    return 0;
}
static uint8_t ids[5]={0,1,2,3,4};
static unsigned active=1;
static int activations, deactivations;
static uint8_t zmk_keymap_layer_index_to_id(uint8_t i) { return i<5 ? ids[i] : UINT8_MAX; }
static uint8_t zmk_keymap_layer_default(void) { return 0; }
static bool zmk_keymap_layer_active(uint8_t id) { return id<32 && (active & (1U<<id)); }
static int zmk_keymap_layer_activate(uint8_t id) { assert(id<5); activations++; active|=(1U<<id); return 0; }
static int zmk_keymap_layer_deactivate(uint8_t id) { assert(id!=0 && id<5); deactivations++; active&=~(1U<<id); return 0; }
static int32_t endpoint_setting=-1, os_setting=-1;
static int zmk_os_detection_current(void) { return 1; }
static int32_t zmk_default_layer_get_endpoint(uint8_t i) { assert(i>=1 && i<CORNE_DYA_ENDPOINT_COUNT); return endpoint_setting; }
static int32_t zmk_default_layer_get_os(uint8_t i) { assert(i==1); return os_setting; }
'''
    functions = [function(header,"corne_dya_endpoint_index"),function(handler,"describe_endpoint")]
    functions += [function(core,n) for n in ("apply_layer","resolve_value","current_managed_layer",
                                             "zmk_default_layer_resolve_current","resolve_and_apply")]
    checks=r'''
int main(void) {
    bool usb; uint32_t p;
    struct zmk_endpoint_instance ep={.transport=ZMK_TRANSPORT_USB};
    assert(corne_dya_endpoint_index(ep)==1);
    describe_endpoint(1,&usb,&p); assert(usb && p==0);
    ep.transport=ZMK_TRANSPORT_BLE;
    for(uint8_t i=0;i<5;i++) {
        ep.ble.profile_index=i;
        uint8_t dya=corne_dya_endpoint_index(ep);
        assert(dya==i+2);
        describe_endpoint(dya,&usb,&p); assert(!usb && p==i);
    }
    active=3; endpoint_setting=-1;
    assert(zmk_default_layer_resolve_current()==1);
    resolve_and_apply("unset");
    assert(active==3 && activations==0 && deactivations==0);
    endpoint_setting=-2; os_setting=-1;
    resolve_and_apply("unset OS");
    assert(active==3 && activations==0 && deactivations==0);
    endpoint_setting=0; resolve_and_apply("explicit base");
    assert(active==1 && deactivations==1);
    endpoint_setting=-2; os_setting=1; resolve_and_apply("explicit OS");
    assert(active==3 && activations==1);
    ids[0]=4; ids[1]=0; ids[4]=1; active=1;
    endpoint_setting=0; resolve_and_apply("reordered index"); assert(active==17);
    endpoint_setting=1; resolve_and_apply("default ID"); assert(active==1);
    endpoint_setting=99; int before=activations+deactivations;
    resolve_and_apply("invalid target"); assert(activations+deactivations==before && active==1);
    return 0;
}
'''
    compile_run("Endpoint mapping, UNSET, explicit OS mapping, layer ID/index safety",
                prefix+"\n".join(functions)+checks)

    ble=(OVERLAY/"os_detection_ble.c").read_text()
    prefix=r'''
#include <stdbool.h>
#include <stdint.h>
#include <assert.h>
#define ZMK_BLE_PROFILE_COUNT 5
#define CONFIG_ZMK_OS_DETECTION_BLE_SETTLE_MS 1000
#define LOG_DBG(...) ((void)0)
#define K_MSEC(x) (x)
typedef int atomic_t;
static atomic_t corne_v18_5_observer_ready;
static int atomic_get(atomic_t *p) { return *p; }
enum zmk_os { ZMK_OS_UNKNOWN, ZMK_OS_WINDOWS, ZMK_OS_MACOS, ZMK_OS_LINUX, ZMK_OS_IOS, ZMK_OS_ANDROID };
struct ble_fp_stats {
    uint16_t att_mtu, initial_conn_interval;
    uint8_t report_map_reads, hids_info_reads, report_ref_reads, pnp_id_reads, appearance_reads;
    bool ancs_or_ams_present;
};
static struct ble_fp_stats profile_stats[ZMK_BLE_PROFILE_COUNT];
static struct { int work; bool settled; } profile_settle[ZMK_BLE_PROFILE_COUNT];
struct bt_conn {int profile;};
struct bt_gatt_attr {int uuid;};
#define BT_GATT_PERM_READ 1
#define BT_GATT_PERM_WRITE 2
#define BT_GATT_PERM_READ_ENCRYPT 4
#define BT_GATT_PERM_READ_AUTHEN 16
#define BT_GATT_PERM_READ_LESC 128
#define CORNE_GATT_READ_MASK (BT_GATT_PERM_READ|BT_GATT_PERM_READ_ENCRYPT|BT_GATT_PERM_READ_AUTHEN|BT_GATT_PERM_READ_LESC)
uint8_t __real_bt_gatt_check_perm(struct bt_conn*,const struct bt_gatt_attr*,uint16_t);
uint8_t bt_gatt_check_perm(struct bt_conn*,const struct bt_gatt_attr*,uint16_t);
extern uint8_t permission_error;
extern unsigned permission_calls;
#define BT_UUID_HIDS_REPORT_MAP 1
#define BT_UUID_HIDS_INFO 2
#define BT_UUID_HIDS_REPORT 3
#define BT_UUID_DIS_PNP_ID 4
#define BT_UUID_GAP_APPEARANCE 5
static int bt_uuid_cmp(int a,int b) {return a-b;}
static int profile_index_for_conn(struct bt_conn *conn) {return conn?conn->profile:-1;}
static int scheduled;
static void k_work_reschedule(int *work,int delay) { assert(delay==1000); scheduled++; }
'''
    functions="\n".join(function(ble,n) for n in ("zmk_os_classify_ble",
                      "os_detection_ble_read_authorize","__wrap_bt_gatt_check_perm"))
    checks=r'''
int main(void) {
    struct bt_conn conn={.profile=0};
    struct bt_gatt_attr attr={.uuid=BT_UUID_HIDS_REPORT_MAP};
    assert(bt_gatt_check_perm(&conn,&attr,CORNE_GATT_READ_MASK)==0);
    assert(!scheduled && profile_stats[0].report_map_reads==0);
    corne_v18_5_observer_ready=1;
    /* A denied read must remain denied and must never feed the classifier. */
    for(unsigned err=1;err<=255;err++){
        permission_error=(uint8_t)err;
        assert(bt_gatt_check_perm(&conn,&attr,CORNE_GATT_READ_MASK)==err);
    }
    assert(!scheduled && profile_stats[0].report_map_reads==0);
    permission_error=0;
    assert(bt_gatt_check_perm(&conn,&attr,BT_GATT_PERM_WRITE)==0);
    assert(bt_gatt_check_perm(&conn,&attr,BT_GATT_PERM_READ_ENCRYPT)==0);
    assert(!scheduled && profile_stats[0].report_map_reads==0);
    assert(bt_gatt_check_perm(&conn,&attr,CORNE_GATT_READ_MASK)==0);
    attr.uuid=BT_UUID_HIDS_INFO; assert(bt_gatt_check_perm(&conn,&attr,CORNE_GATT_READ_MASK)==0);
    attr.uuid=BT_UUID_DIS_PNP_ID; assert(bt_gatt_check_perm(&conn,&attr,CORNE_GATT_READ_MASK)==0);
    assert(zmk_os_classify_ble(&profile_stats[0])==ZMK_OS_ANDROID);
    attr.uuid=BT_UUID_GAP_APPEARANCE; assert(bt_gatt_check_perm(&conn,&attr,CORNE_GATT_READ_MASK)==0);
    assert(zmk_os_classify_ble(&profile_stats[0])==ZMK_OS_WINDOWS && scheduled==4);
    attr.uuid=99;
    for(int i=0;i<100;i++) assert(bt_gatt_check_perm(&conn,&attr,CORNE_GATT_READ_MASK)==0);
    assert(scheduled==4);
    profile_settle[0].settled=true; attr.uuid=BT_UUID_HIDS_REPORT_MAP;
    assert(bt_gatt_check_perm(&conn,&attr,CORNE_GATT_READ_MASK)==0);
    assert(scheduled==4 && profile_stats[0].report_map_reads==1);
    conn.profile=1; assert(bt_gatt_check_perm(&conn,&attr,CORNE_GATT_READ_MASK)==0);
    assert(zmk_os_classify_ble(&profile_stats[1])==ZMK_OS_MACOS && scheduled==5);
    conn.profile=-1; assert(bt_gatt_check_perm(&conn,&attr,CORNE_GATT_READ_MASK)==0); assert(scheduled==5);
    return 0;
}
'''
    real_gatt=r"""
#include <stdint.h>
struct bt_conn {int profile;};
struct bt_gatt_attr {int uuid;};
uint8_t permission_error;
unsigned permission_calls;
uint8_t bt_gatt_check_perm(struct bt_conn *conn,const struct bt_gatt_attr *attr,uint16_t mask) {
    ++permission_calls;
    return permission_error;
}
"""
    compile_run("GNU --wrap in separate C translation units; all 255 denial codes, writes, read mask, OS fingerprint",
                prefix+functions+checks, extra=real_gatt, link_flags=("-Wl,--wrap=bt_gatt_check_perm",))

    custom=(OVERLAY/"studio_custom.h").read_text()
    start=custom.index("#define ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER(")
    macro=[]
    for line in custom[start:].splitlines():
        macro.append(line)
        if not line.endswith("\\"): break
    prefix=r'''
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <assert.h>
typedef struct {int placeholder;} pb_ostream_t;
typedef struct {int placeholder;} pb_field_t;
typedef struct {
    union { bool (*encode)(pb_ostream_t *,const pb_field_t *,void *const *); } funcs;
    void *arg;
} pb_callback_t;
typedef struct {int val;} fake_response;
#define fake_response_init_zero {0}
#define fake_response_fields ((const void *)0)
#define LOG_DBG(...) ((void)0)
static bool zmk_rpc_custom_subsystem_encode_response_payload(
    pb_ostream_t *stream,const pb_field_t *field,const void *fields,const void *response) {return true;}
'''
    checks=r'''
ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER(test, fake_response)
int main(void) {
    pb_callback_t first,second;
    fake_response *p=zmk_rpc_custom_subsystem_response_buffer_allocate_test(&first);
    p->val=123;
    assert(first.funcs.encode(NULL,NULL,&first.arg));
    p=zmk_rpc_custom_subsystem_response_buffer_allocate_test(&second);
    assert(p->val==0 && first.arg!=second.arg);
    assert(!first.funcs.encode(NULL,NULL,&first.arg));
    assert(second.funcs.encode(NULL,NULL,&second.arg));
    return 0;
}
'''
    compile_run("Custom RPC cookie and stale response rejection",prefix+"\n".join(macro)+"\n"+checks)
    assert "select BT_GATT_AUTHORIZATION_CUSTOM" not in (OVERLAY/"os_detection.Kconfig").read_text()
    assert "zmk_endpoint_get_selected()" not in (OVERLAY/"os_detection_core.c").read_text()
    assert "bt_gatt_authorization_cb_register" not in ble
    print("All focused V18.5 host tests passed.")

if __name__ == "__main__":
    main()
