#!/usr/bin/env python3
# Host tests of actual transformed V15 source; not an ARM/module build.
from pathlib import Path
import importlib.util
import json, re, subprocess, tempfile
import yaml
from test_v13_host import STUB, BODY
from test_v12_host import run_c
ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/"dya/v18"
spec=importlib.util.spec_from_file_location("install_v18",ROOT/"scripts/install_v18.py")
mod=importlib.util.module_from_spec(spec);spec.loader.exec_module(mod)
def write(path,data):
    path.parent.mkdir(parents=True,exist_ok=True)
    if isinstance(data,str): path.write_text(data)
    else: path.write_bytes(data)
def git(path,*args):
    return subprocess.check_output(["git","-C",str(path),*args],text=True).strip()
def test_activity(right):
    s=STUB.replace("TEST_RIGHT",str(int(right)))
    s=s.replace("static unsigned int irq_lock(void){assert(irq_depth==0);irq_depth++;return 0;}",
        "static unsigned int irq_lock(void){unsigned int prev=irq_depth;irq_depth++;return prev;}")
    s=s.replace("static void irq_unlock(unsigned int key){assert(irq_depth==1);irq_depth--;}",
        "static void irq_unlock(unsigned int key){assert(irq_depth==(int)key+1);irq_depth=(int)key;}")
    s+=r'''
#include <sys/types.h>
typedef ssize_t (*settings_read_cb)(void*,void*,size_t);
static int timeout_store_rc,timeout_stores;
static bool run_during_store;
void activity_work_handler(struct k_work*);
static int settings_save_one(const char *name,const void *data,size_t size){
    assert(!irq_depth);assert(!strcmp(name,"corne_activity_v18/pair"));assert(size==8);
    timeout_stores++;
    if(run_during_store){activity_work_handler(NULL);assert(offs==0);}
    return timeout_store_rc;
}
static ssize_t load_pair(void *arg,void *dst,size_t len){memcpy(dst,arg,len);return len;}
#define SETTINGS_STATIC_HANDLER_DEFINE(id,key,get,set,commit,export)
'''
    code=mod.activity_source().decode().replace('#include "corne_v18_activity.inc"',
                      (SRC/"corne_v18_activity.inc").read_text())
    code=re.sub(r"^#include .*\n","",code,flags=re.M)
    header=re.sub(r"^#(?:include|pragma) .*\n","",(SRC/"corne_v18_limits.h").read_text(),flags=re.M)
    body=BODY.replace("static void reset(void){",'''static void reset(void){
 corne_limits=(struct corne_v18_limits){CONFIG_ZMK_IDLE_TIMEOUT,CONFIG_ZMK_IDLE_SLEEP_TIMEOUT};
 corne_limits_writing=0;timeout_store_rc=timeout_stores=0;run_during_store=false;''')
    extra=r'''
 reset();assert(corne_v18_get_limits().idle_ms==60000 && corne_v18_get_limits().sleep_ms==3600000);
 assert(corne_v18_set_limits((struct corne_v18_limits){999,60000})==-EINVAL);
 assert(corne_v18_set_limits((struct corne_v18_limits){70000,60000})==-EINVAL);
 assert(corne_v18_set_limits((struct corne_v18_limits){0,59999})==-EINVAL);
 assert(corne_v18_set_limits((struct corne_v18_limits){0,UINT32_MAX})==-EINVAL);
 assert(timeout_stores==0);
 assert(!corne_v18_set_limits((struct corne_v18_limits){60000,3600000}));
 assert(timeout_stores==0);
 assert(!corne_v18_set_limits((struct corne_v18_limits){1000,60000}));
 now=1000;work();assert(zmk_activity_get_state()==ZMK_ACTIVITY_ACTIVE);
 now=1001;work();assert(zmk_activity_get_state()==ZMK_ACTIVITY_IDLE);
 now=59999;work();assert(!offs);
 now=60000;work();assert(offs==1);
 reset();assert(!corne_v18_set_limits((struct corne_v18_limits){0,0}));
 now=7200000;work();assert(!offs&&zmk_activity_get_state()==ZMK_ACTIVITY_ACTIVE);
 corne_activity_request_sleep();work();assert(offs==1);
 reset();assert(!corne_v18_set_limits((struct corne_v18_limits){1000,60000}));
 power.USBREGSTATUS=1;now=60000;work();assert(!offs);
 reset();now=61000;work();assert(zmk_activity_get_state()==ZMK_ACTIVITY_IDLE);
 assert(!corne_v18_set_limits((struct corne_v18_limits){120000,3600000}));
 work();assert(zmk_activity_get_state()==ZMK_ACTIVITY_ACTIVE);
 reset();corne_activity_request_sleep();
 assert(corne_v18_set_limits((struct corne_v18_limits){1000,60000})==-EBUSY);
 reset();sleep_transition=1;
 assert(corne_v18_set_limits((struct corne_v18_limits){1000,60000})==-EBUSY);
 reset();now=3600000;run_during_store=true;
 assert(!corne_v18_set_limits((struct corne_v18_limits){120000,7200000}));
 assert(!offs);work();assert(!offs);
#if CONFIG_ZMK_SPLIT_ROLE_CENTRAL
 assert(timeout_stores==1);
 timeout_store_rc=-EIO;
 assert(corne_v18_set_limits((struct corne_v18_limits){1000,60000})==-EIO);
 assert(corne_v18_get_limits().idle_ms==120000);
 assert(!corne_limits_writing);
 struct corne_v18_limits loaded={2000,120000};
 assert(!corne_limits_load("pair",sizeof(loaded),load_pair,&loaded));
 assert(corne_v18_get_limits().sleep_ms==120000);
 loaded.idle_ms=UINT32_MAX;
 assert(!corne_limits_load("pair",sizeof(loaded),load_pair,&loaded));
 assert(corne_v18_get_limits().idle_ms==2000);
 assert(corne_v18_receive_limits(CORNE_V18_SYNC_TAG|1000,60000)==-ENOTSUP);
#else
 assert(timeout_stores==0);
 assert(corne_v18_receive_limits(1000,60000)==-EINVAL);
 assert(!corne_v18_receive_limits(CORNE_V18_SYNC_TAG|1000,60000));
 assert(corne_v18_get_limits().idle_ms==1000 && timeout_stores==0);
 assert(corne_v18_receive_limits(CORNE_V18_SYNC_TAG|999,60000)==-EINVAL);
 assert(corne_v18_get_limits().idle_ms==1000);
#endif
'''
    assert body.count(" return 0;\n}\n")==1
    body=body.replace(" return 0;\n}\n",extra+" return 0;\n}\n")
    run_c(s+header+code+body,"V18 actual V15 state machine + timeout policy "+("right" if right else "left"))

def fixture_base(base,central):
    for target,original in (
        ("zmk/app/src/activity.c","patches/activity_v8.c"),
        ("zmk-ws2812-driver/src/widget.c","patches/ws2812_widget.c"),
        ("zmk-ws2812-driver/src/behaviors/behavior_ws2812_activity_sync.c",
         "patches/behavior_ws2812_activity_sync_v8.c")):
        write(base/target,(ROOT/original).read_bytes())
    if not central: return
    for name in ("eyelash_corne.keymap","eyelash_corne.conf"):
        write(base/"config"/name,(ROOT/"config"/name).read_bytes())
    write(base/"zmk/app/CMakeLists.txt",
          "                        ${ZEPHYR_ZMK_STUDIO_MESSAGES_MODULE_DIR}/proto/zmk/custom.proto\n")
    write(base/"zmk/app/src/studio/CMakeLists.txt",
          "target_sources(app PRIVATE corne_encoder_rpc.c corne_ble_rpc.c)\n")
    for module in mod.MODULES:
        d=base/"modules"/module["module"]
        write(d/"proto/fixture.proto",(ROOT/module["contract"]).read_bytes())
        write(d/"Kconfig","config "+(module["kconfig"] or "ZMK_DEFAULT_LAYER")+"\n    bool\n")
        write(d/"src/fixture.c","ZMK_RPC_CUSTOM_SUBSYSTEM("+module["subsystem"]+", &meta, handler);\n")
        if module["module"] in ("zmk-feature-runtime-macro","zmk-feature-runtime-tapdance","zmk-feature-default-layer"):
            f=module["module"].removeprefix("zmk-feature-").replace("-","_")
            write(d/"dts/behaviors"/(f+".dtsi"),"/* fixture; not real DTS */\n")
        git(d,"init","-q");git(d,"add",".")
        git(d,"-c","user.name=Test","-c","user.email=test@example.invalid",
            "commit","-qm","schema and registration fixture")
def test_install():
    mod.inventory()
    for m in mod.MODULES:
        proto=(ROOT/m["contract"]).read_text()
        assert mod.contract(proto)==mod.contract("// formatting\n"+proto+"\n")
        changed,n=re.subn(r"=\s*1\s*;","= 999;",proto,count=1)
        assert n==1 and mod.contract(changed)!=mod.contract(proto)
    with tempfile.TemporaryDirectory() as td:
        base=Path(td)/"base";audit=Path(td)/"audit"
        fixture_base(base,True)
        mod.install(base,audit,True)
        mod.verify(base,True)
        changes=json.loads((audit/"v18-source-changes.json").read_text())
        assert len(changes)>=13
        key=(base/"config/eyelash_corne.keymap").read_text()
        assert key.replace("#include <behaviors/runtime_macro.dtsi>\n","").replace(
            "#include <behaviors/runtime_tapdance.dtsi>\n","").replace("#include <behaviors/default_layer.dtsi>\n","")==(
                ROOT/"config/eyelash_corne.keymap").read_text()
        assert len(json.loads((audit/"v18-dependencies.json").read_text()))==6
        assert "corne_v18_settings_rpc.c" in (base/"zmk/app/src/studio/CMakeLists.txt").read_text()
    with tempfile.TemporaryDirectory() as td:
        base=Path(td)/"base";audit=Path(td)/"audit";fixture_base(base,False)
        mod.install(base,audit,False);mod.verify(base,False)
        assert not (base/"zmk/app/src/studio/corne_v18_settings_rpc.c").exists()
        assert (base/"zmk-ws2812-driver/src/widget.c").read_bytes()==(ROOT/"patches/ws2812_widget.c").read_bytes()
    with tempfile.TemporaryDirectory() as td:
        base=Path(td)/"base";audit=Path(td)/"audit";fixture_base(base,True)
        bad=base/"modules"/mod.MODULES[0]["module"]/"proto/fixture.proto"
        bad.write_text(bad.read_text().replace("bytes bytes_value = 1;","bytes bytes_value = 99;",1))
        before=(base/"zmk/app/src/activity.c").read_bytes()
        try: mod.install(base,audit,True)
        except RuntimeError as e: assert "contract mismatch" in str(e)
        else: raise AssertionError("Mismatched module passed")
        assert (base/"zmk/app/src/activity.c").read_bytes()==before
    print("PASS: exact client schemas, six module contract/registration fixtures, left/right install, fail-closed drift")
def test_workflow():
    wf=yaml.safe_load((ROOT/".github/workflows/build.yml").read_text())
    assert wf[True]["workflow_dispatch"] is None
    names=[s["name"] for s in wf["jobs"]["build"]["steps"]]
    assert names.index("Install V18 runtime features and shared timeout policy")>names.index("Prepare DYA Custom RPC and Fast Keymap")
    assert names.index("Install V18 runtime features and shared timeout policy")<names.index("West Zephyr export")
    assert wf["jobs"]["merge"]["steps"][0]["with"]["name"]=="firmware"
    assert len(yaml.safe_load((ROOT/"build.yaml").read_text())["include"])==4
    for n in [m["contract"] for m in mod.MODULES]+[
            "dya/v18/proto/"+s+ext for s in mod.LOCAL_SCHEMAS for ext in (".proto",".options")]:
        assert (ROOT/n).is_file()
        if (ROOT/".git").exists(): git(ROOT,"ls-files","--error-unmatch","--",n)
    print("PASS: one V18 automatic build, 4 UF2, all protocol files tracked")

def test_rpc():
    from v17_proto_fixture import make_header
    fix=ROOT/"tests/fixtures/v18"
    with tempfile.TemporaryDirectory() as td:
        t=Path(td)
        for h in ("zephyr/kernel.h","zephyr/device.h","zephyr/sys/util.h",
                  "zephyr/sys/atomic.h","zephyr/sys/iterable_sections.h",
                  "zephyr/logging/log.h","zmk/behavior.h","zmk/split/central.h",
                  "zmk/studio/core.h","zmk/studio/custom.h",
                  "zmk/studio/corne_studio_v17.h","zmk/ble.h","pb_decode.h","pb_encode.h"):
            write(t/h,'#include "rpc_api.h"\n')
        write(t/"zmk/corne_v18_limits.h",(SRC/"corne_v18_limits.h").read_bytes())
        for name in mod.LOCAL_SCHEMAS:
            proto=SRC/"proto"/(name+".proto")
            write(t/"proto"/(name+".pb.h"),
                  make_header(proto.read_text(),proto.with_suffix(".options").read_text()))
        for name in ("settings","info"):
            exe=t/name
            subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror",
                "-Wno-unused-parameter","-Wno-unused-function","-Wno-unused-variable",
                "-I",str(t),"-I",str(fix),"-I",str(SRC),
                str(fix/("test_"+name+"_rpc.c")),"-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)

def test_client_contract_git_eol():
    # Reproduce V18 CI failure with Windows Git settings, not just an
    # archive with matching bytes or a repository with autocrlf disabled.
    with tempfile.TemporaryDirectory() as td:
        t=Path(td); src=t/"windows"; src.mkdir()
        write(src/".gitignore",(ROOT/".gitignore").read_bytes())
        for spec in mod.MODULES:
            raw=(ROOT/spec["contract"]).read_bytes()
            lf=raw.replace(b"\r\n",b"\n")
            crlf=lf.replace(b"\n",b"\r\n")
            f=src/spec["contract"]
            write(f,crlf)
            expected=mod.verify_client_contract(f,spec)
            write(f,lf)
            assert mod.verify_client_contract(f,spec)==expected
            for bad in (lf+b"\n",lf.replace(b" = 1;",b" = 999;",1),b"\xef\xbb\xbf"+lf):
                assert bad!=lf
                write(f,bad)
                try: mod.verify_client_contract(f,spec)
                except RuntimeError as exc: assert "Modified exact client contract" in str(exc)
                else: raise AssertionError("Changed protocol accepted")
            f.unlink()
            try: mod.verify_client_contract(f,spec)
            except RuntimeError as exc: assert "Missing exact client contract" in str(exc)
            else: raise AssertionError("Missing protocol accepted")
            write(f,crlf)
        git(src,"init","-q")
        git(src,"config","core.autocrlf","true")
        git(src,"add","--all")
        git(src,"-c","user.name=Test","-c","user.email=test@example.invalid",
            "commit","-qm","Windows newline regression")
        clean=t/"linux"
        subprocess.run(["git","-c","core.autocrlf=false","clone","-q",str(src),str(clean)],check=True)
        for spec in mod.MODULES:
            f=clean/spec["contract"]
            assert b"\r\n" not in f.read_bytes()
            assert b"\r\n" in (src/spec["contract"]).read_bytes()
            assert mod.verify_client_contract(f,spec)==mod.verify_client_contract(src/spec["contract"],spec)
    print("PASS: all six contracts survive Windows CRLF -> Git -> Linux LF; changed/missing content rejected")

if __name__=="__main__":
    test_client_contract_git_eol();test_install();test_activity(False);test_activity(True);test_rpc();test_workflow()
