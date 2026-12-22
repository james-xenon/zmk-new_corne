#!/usr/bin/env python3
# Host tests of active integrated power and DYA sources; not an ARM/module build.
from pathlib import Path
import importlib.util
import sys
import json, re, subprocess, tempfile
import yaml
from test_v13_host import STUB, BODY
from test_v12_host import run_c
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/"scripts"))
SRC=ROOT/"dya/v18"
spec=importlib.util.spec_from_file_location("install_v18",ROOT/"scripts/install_v18.py")
mod=importlib.util.module_from_spec(spec);spec.loader.exec_module(mod)
TEST_REVISION="0123456789abcdef0123456789abcdef01234567"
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
    s+=r"""
#define CONFIG_CORNE_DIRECT_DISPLAY 1
#define CONFIG_ZMK_DISPLAY 1
static int display_drain_rc,display_drains;
static bool display_activity;
"""
    code=mod.activity_source().decode().replace('#include "corne_v18_activity.inc"',
                      (SRC/"corne_v18_activity.inc").read_text())
    code=re.sub(r"^#include .*\n","",code,flags=re.M)
    code+=r"""
int corne_direct_display_prepare_sleep(void){
    assert(!irq_depth&&corne_activity_sleep_transition());
    display_drains++;
    if(display_activity)note_activity();
    return display_drain_rc;
}
"""
    header=re.sub(r"^#(?:include|pragma) .*\n","",(SRC/"corne_v18_limits.h").read_text(),flags=re.M)
    body=BODY.replace("static void reset(void){",'''static void reset(void){
 corne_limits=(struct corne_v18_limits){CONFIG_ZMK_IDLE_TIMEOUT,CONFIG_ZMK_IDLE_SLEEP_TIMEOUT};
 corne_limits_writing=0;timeout_store_rc=timeout_stores=0;run_during_store=false;
 display_drain_rc=display_drains=0;display_activity=false;''')
    extra=r'''
 reset();now=3600000;display_drain_rc=-EIO;work();assert(display_drains==1&&!offs&&!resumes&&!sleep_transition);
 reset();now=3600000;display_activity=true;work();assert(display_drains==1&&!offs&&!resumes&&!sleep_transition);
 reset();now=3600000;work();assert(display_drains==1&&offs==1);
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


DEFAULT_LAYER_FIXTURE = r"""
/* zmk_endpoint_get_selected() and zmk_keymap_layer_activate(zmk_keymap_layer_index_to_id(layer), true) */
static void apply(int layer) {
    struct zmk_endpoint_instance endpoint = zmk_endpoint_get_selected();
    int i = endpoint.transport;
    zmk_keymap_layer_deactivate(zmk_keymap_layer_index_to_id(i), true);
    zmk_keymap_layer_activate(zmk_keymap_layer_index_to_id(layer), true);
}
"""

def test_default_layer_port():
    source=DEFAULT_LAYER_FIXTURE
    updated,counts=mod.port_default_layer_source(source)
    assert counts=={"endpoint":1,"activate":1,"deactivate":1},counts
    assert source.splitlines()[1]==updated.splitlines()[1]  # original comment
    assert "endpoint = zmk_endpoints_selected();" in updated
    assert "zmk_keymap_layer_deactivate(zmk_keymap_layer_index_to_id(i));" in updated
    assert "zmk_keymap_layer_activate(zmk_keymap_layer_index_to_id(layer));" in updated
    assert mod.port_default_layer_source(updated)==(updated,{"endpoint":0,"activate":0,"deactivate":0})
    unknown='zmk_keymap_layer_activate(id, false);'
    assert mod.port_default_layer_source(unknown)[0]==unknown
    literal='const char *s="zmk_endpoint_get_selected()";'
    assert mod.port_default_layer_source(literal)[0]==literal
    with tempfile.TemporaryDirectory() as td:
        t=Path(td)
        c=t/"test.c"
        write(c, r"""
#include <assert.h>
struct zmk_endpoint_instance { int transport; };
static struct zmk_endpoint_instance zmk_endpoints_selected(void) { return (struct zmk_endpoint_instance){0}; }
typedef unsigned char zmk_keymap_layer_id_t;
static zmk_keymap_layer_id_t zmk_keymap_layer_index_to_id(int i) { return (zmk_keymap_layer_id_t)i; }
static int enabled,disabled;
static int zmk_keymap_layer_activate(zmk_keymap_layer_id_t id){enabled=id;return 0;}
static int zmk_keymap_layer_deactivate(zmk_keymap_layer_id_t id){disabled=id;return 0;}
"""+updated+"\nint main(void) { apply(1); assert(enabled==1 && disabled==0); return 0; }\n")
        subprocess.run(["cc","-std=c11","-Wall","-Wextra","-Werror",str(c),"-o",str(t/"test")],check=True)
        subprocess.run([str(t/"test")],check=True)

    with tempfile.TemporaryDirectory() as td:
        base=Path(td)/"base"; audit=Path(td)/"audit";audit.mkdir()
        fixture_base(base,True)
        module=base/"modules/zmk-feature-default-layer"
        proto=module/"proto/fixture.proto"
        alternate=module/"src/rpc/schema.proto"
        write(alternate,proto.read_bytes());proto.unlink()
        # Contract discovery also works outside the legacy proto directory.
        report=mod.validate_modules(base,audit)
        assert report[-1]["matched_proto"]=="src/rpc/schema.proto"
        original=alternate.read_bytes()
        # Wrong field tag is still a hard failure; diagnostic records both sides.
        changed,n=re.subn(rb"=\s*1\s*;",b"= 999;",original,count=1)
        assert n==1
        alternate.write_bytes(changed)
        try:mod.validate_modules(base,audit)
        except RuntimeError as e: assert "contract mismatch" in str(e)
        else:raise AssertionError("Incompatible default layer schema accepted")
        rows=json.loads((audit/"v18-dependencies.json").read_text())
        candidate=rows[-1]["schema_candidates"][0]
        assert candidate["missing_declarations"] and candidate["extra_declarations"]
        alternate.write_bytes(original)
        # Duplicate matches are not silently accepted.
        write(proto,original)
        try:mod.validate_modules(base,audit)
        except RuntimeError as e: assert "contract mismatch" in str(e)
        else:raise AssertionError("Ambiguous default layer schema accepted")
    print("PASS: V18.2 known Default Layer call forms compiled against 0.3.0-shaped interfaces; strict schema diagnostics")


LEGACY_LINKER_API = r"""
function(zephyr_linker_sources location)
  if("${location}" STREQUAL "SECTIONS")
    set(snippet_path "rom")
  elseif("${location}" STREQUAL "RAM_SECTIONS")
    set(snippet_path "ram_noinit")
  elseif("${location}" STREQUAL "DATA_SECTIONS")
    set(snippet_path "ram_data")
  else()
    message(FATAL_ERROR "Must choose valid location for linker snippet.")
  endif()
  foreach(file IN LISTS ARGN)
    if(NOT EXISTS "${CMAKE_CURRENT_LIST_DIR}/${file}")
      message(FATAL_ERROR "Missing snippet")
    endif()
    file(APPEND "${CMAKE_CURRENT_LIST_DIR}/result.txt" "${snippet_path}:${file}\n")
  endforeach()
endfunction()
"""
ROM_SNIPPET = r"""
/* Read-only descriptors */
#include <zephyr/linker/iterable_sections.h>
ITERABLE_SECTION_ROM(corne_fixture_descriptor, Z_LINK_ITERABLE_SUBALIGN)
"""
RAM_SNIPPET = "ITERABLE_SECTION_RAM(corne_fixture_record, 4)\n"
MODULE_CMAKE = """# zephyr_linker_sources(ROM_SECTIONS comment.ld)
zephyr_linker_sources(ROM_SECTIONS include/linker/rom.ld)
zephyr_linker_sources(DATA_SECTIONS include/linker/ram.ld)
"""
def test_linker_port():
    from port_v18_linker import plan, locations, rom_only
    assert locations(LEGACY_LINKER_API)=={"SECTIONS","RAM_SECTIONS","DATA_SECTIONS"}
    assert rom_only(ROM_SNIPPET)
    assert not rom_only(RAM_SNIPPET)
    assert not rom_only(ROM_SNIPPET+RAM_SNIPPET)
    assert not rom_only(ROM_SNIPPET+"\n#include <unreviewed.h>\n")
    assert not rom_only("/* ITERABLE_SECTION_ROM(x,4) */")
    with tempfile.TemporaryDirectory() as td:
        t=Path(td); base=t/"base";audit=t/"audit";audit.mkdir()
        ext=base/"zephyr/cmake/modules/extensions.cmake"
        write(ext,LEGACY_LINKER_API)
        module=base/"modules/zmk-feature-custom-settings"
        cmake=module/"CMakeLists.txt"
        write(cmake,MODULE_CMAKE)
        rom=module/"include/linker/rom.ld"
        ram=module/"include/linker/ram.ld"
        write(rom,ROM_SNIPPET);write(ram,RAM_SNIPPET)
        wrapper=module/"configure.cmake"
        write(wrapper,'include("'+str(ext)+'")\ninclude("${CMAKE_CURRENT_LIST_DIR}/CMakeLists.txt")\n')
        def configure():
            return subprocess.run(["cmake","-P",str(wrapper)],capture_output=True,text=True)
        before=configure()
        assert before.returncode and "Must choose valid location" in before.stderr
        edits=plan(base,["zmk-feature-custom-settings"],audit)
        assert set(edits)=={cmake}
        assert edits[cmake].decode()==MODULE_CMAKE.replace(
            "ROM_SECTIONS include/linker/rom.ld","SECTIONS include/linker/rom.ld")
        assert cmake.read_text()==MODULE_CMAKE # plan performs no writes
        cmake.write_bytes(edits[cmake])
        after=configure()
        assert after.returncode==0,after.stderr
        assert (module/"result.txt").read_text()=="rom:include/linker/rom.ld\nram_data:include/linker/ram.ld\n"
        assert rom.read_text()==ROM_SNIPPET and ram.read_text()==RAM_SNIPPET
        assert plan(base,["zmk-feature-custom-settings"],audit)=={}
        # Unsupported/mixed scripts must never be mapped to a different region.
        cmake.write_text(MODULE_CMAKE)
        rom.write_text(ROM_SNIPPET+RAM_SNIPPET)
        try: plan(base,["zmk-feature-custom-settings"],audit)
        except RuntimeError as exc: assert "body needs review" in str(exc)
        else: raise AssertionError("Mixed ROM/RAM snippet was accepted")
        assert cmake.read_text()==MODULE_CMAKE
        rom.write_text(ROM_SNIPPET)
        cmake.write_text(MODULE_CMAKE.replace("ROM_SECTIONS include/linker/rom.ld",
                                             "UNKNOWN_SECTIONS include/linker/rom.ld"))
        try: plan(base,["zmk-feature-custom-settings"],audit)
        except RuntimeError as exc: assert "Unsupported linker location" in str(exc)
        else: raise AssertionError("Unknown section was accepted")
    print("PASS: actual CMake fixture reproduces unsupported ROM_SECTIONS; verified port; RAM and snippet bytes untouched; rejects mixed/unknown sections")

def fixture_base(base,central):
    for target,source in mod.power_sources(base).items():
        write(target,source)
    if not central: return
    write(base/"zephyr/cmake/modules/extensions.cmake",LEGACY_LINKER_API)
    custom=base/"modules/zmk-feature-custom-settings"
    write(custom/"CMakeLists.txt",MODULE_CMAKE)
    write(custom/"include/linker/rom.ld",ROM_SNIPPET)
    write(custom/"include/linker/ram.ld",RAM_SNIPPET)
    for name in ("eyelash_corne.keymap","eyelash_corne.conf"):
        write(base/"config"/name,(ROOT/"config"/name).read_bytes())
    write(base/"zmk/app/CMakeLists.txt",
          "                        ${ZEPHYR_ZMK_STUDIO_MESSAGES_MODULE_DIR}/proto/zmk/custom.proto\n")
    write(base/"zmk/app/src/studio/CMakeLists.txt",
          "target_sources(app PRIVATE corne_encoder_rpc.c corne_ble_rpc.c)\n")
    # Target signatures match the stock v0.3.0 headers.
    write(base/"zmk/app/include/zmk/endpoints.h",
          "struct zmk_endpoint_instance zmk_endpoints_selected(void);\n")
    write(base/"zmk/app/include/zmk/keymap.h",
          "int zmk_keymap_layer_activate(zmk_keymap_layer_id_t layer);\n"
          "int zmk_keymap_layer_deactivate(zmk_keymap_layer_id_t layer);\n")
    for module in mod.MODULES:
        d=base/"modules"/module["module"]
        write(d/"proto/fixture.proto",(ROOT/module["contract"]).read_bytes())
        write(d/"Kconfig","config "+(module["kconfig"] or "ZMK_DEFAULT_LAYER")+"\n    bool\n")
        write(d/"src/fixture.c","ZMK_RPC_CUSTOM_SUBSYSTEM("+module["subsystem"]+", &meta, handler);\n")
        if module["module"] in ("zmk-feature-runtime-macro","zmk-feature-runtime-tapdance","zmk-feature-default-layer"):
            f=module["module"].removeprefix("zmk-feature-").replace("-","_")
            write(d/"dts/behaviors"/(f+".dtsi"),"/* fixture; not real DTS */\n")
        if module["module"]=="zmk-feature-default-layer":
            k=d/"Kconfig"
            k.write_text(k.read_text()+"config ZMK_DEFAULT_LAYER_MIN_INDEX\n    int\n"
                         "config ZMK_DEFAULT_LAYER_MAX_INDEX\n    int\n"
                         "config ZMK_DEFAULT_LAYER_OS_DETECTION\n    bool\n")
            # Test the observed call forms, not a full upstream checkout.
            write(d/"src/default_layer.c",DEFAULT_LAYER_FIXTURE)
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
        snapshot={p:p.read_bytes() for p in mod.power_sources(base)}
        mod.install(base,audit,True,revision=TEST_REVISION)
        assert all(p.read_bytes()==data for p,data in snapshot.items())
        mod.verify(base,True)
        changes=json.loads((audit/"v18-source-changes.json").read_text())
        changed={row["path"] for row in changes}
        assert changed.isdisjoint(str(p.relative_to(base)) for p in snapshot)
        assert "zmk/app/src/studio/corne_build_version.h" in changed
        assert (base/"zmk/app/src/studio/corne_build_version.h").read_bytes()==mod.version_header(TEST_REVISION)
        assert len(changes)>=12
        key=(base/"config/eyelash_corne.keymap").read_text()
        assert key.replace("#include <behaviors/runtime_macro.dtsi>\n","").replace(
            "#include <behaviors/runtime_tapdance.dtsi>\n","").replace("#include <behaviors/default_layer.dtsi>\n","")==(
                ROOT/"config/eyelash_corne.keymap").read_text()
        assert len(json.loads((audit/"v18-dependencies.json").read_text()))==6
        assert "corne_v18_settings_rpc.c" in (base/"zmk/app/src/studio/CMakeLists.txt").read_text()
        ported=(base/"modules/zmk-feature-default-layer/src/default_layer.c").read_text()
        assert ported==mod.port_default_layer_source(DEFAULT_LAYER_FIXTURE)[0]
        settings=(base/"config/eyelash_corne.conf").read_text()
        for opt in ("CONFIG_ZMK_DEFAULT_LAYER_STUDIO_RPC=y",
                    "CONFIG_ZMK_DEFAULT_LAYER_OS_DETECTION=y",
                    "CONFIG_ZMK_DEFAULT_LAYER_MIN_INDEX=0","CONFIG_ZMK_DEFAULT_LAYER_MAX_INDEX=1"):
            assert opt in settings
    with tempfile.TemporaryDirectory() as td:
        base=Path(td)/"base";audit=Path(td)/"audit";fixture_base(base,False)
        snapshot={p:p.read_bytes() for p in mod.power_sources(base)}
        mod.install(base,audit,False,revision=TEST_REVISION);mod.verify(base,False)
        assert json.loads((audit/"v18-source-changes.json").read_text())==[]
        assert all(p.read_bytes()==data for p,data in snapshot.items())
        assert not (base/"zmk/app/src/studio/corne_v18_settings_rpc.c").exists()
        assert (base/"zmk-ws2812-driver/src/widget.c").read_bytes()==(ROOT/"patches/ws2812_widget.c").read_bytes()
    with tempfile.TemporaryDirectory() as td:
        base=Path(td)/"base";audit=Path(td)/"audit";fixture_base(base,True)
        bad=base/"modules"/mod.MODULES[0]["module"]/"proto/fixture.proto"
        bad.write_text(bad.read_text().replace("bytes bytes_value = 1;","bytes bytes_value = 99;",1))
        before=(base/"zmk/app/src/activity.c").read_bytes()
        try: mod.install(base,audit,True,revision=TEST_REVISION)
        except RuntimeError as e: assert "contract mismatch" in str(e)
        else: raise AssertionError("Mismatched module passed")
        assert (base/"zmk/app/src/activity.c").read_bytes()==before
    print("PASS: exact client schemas, six module contract/registration fixtures, left/right install, fail-closed drift")
def test_workflow():
    wf=yaml.safe_load((ROOT/".github/workflows/build.yml").read_text())
    assert wf[True]["workflow_dispatch"] is None
    names=[s["name"] for s in wf["jobs"]["build"]["steps"]]
    assert names.index("Install DYA runtime features and verify integrated sources")>names.index("Prepare DYA Custom RPC and Fast Keymap")
    assert names.index("Install DYA runtime features and verify integrated sources")<names.index("West Zephyr export")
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
        write(t/"corne_build_version.h",mod.version_header(TEST_REVISION))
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


def test_tx_buffer_and_diagnostics():
    # Exercise the exact central configuration and post-build guard, plus
    # the same minimum constraint reported by the real Tap Dance compiler.
    import os
    options=[line for line in (ROOT/"dya/studio.conf").read_text().splitlines()
             if line.startswith("CONFIG_ZMK_STUDIO_RPC_TX_BUF_SIZE=")]
    assert options==["CONFIG_ZMK_STUDIO_RPC_TX_BUF_SIZE=512"]
    size=int(options[0].split("=")[1])
    with tempfile.TemporaryDirectory() as td:
        t=Path(td)
        c=t/"tx.c"
        write(c,'_Static_assert(CONFIG_ZMK_STUDIO_RPC_TX_BUF_SIZE >= 256, "Tap Dance TX minimum");\nint main(void){return 0;}\n')
        for capacity,expected in ((64,False),(256,True),(size,True)):
            r=subprocess.run(["cc","-std=c11",f"-DCONFIG_ZMK_STUDIO_RPC_TX_BUF_SIZE={capacity}",
                              str(c),"-o",str(t/"tx")],capture_output=True,text=True)
            assert (r.returncode==0)==expected,r.stderr
        workflow=yaml.safe_load((ROOT/".github/workflows/build.yml").read_text())
        steps=workflow["jobs"]["build"]["steps"]
        build=next(s for s in steps if s.get("id")=="west_build")
        assert not build.get("continue-on-error",False)
        verify=next(s for s in steps if s["name"]=="Verify DYA candidate compiled with all required options")
        assert "CONFIG_ZMK_STUDIO_RPC_TX_BUF_SIZE=512" in verify["run"]
        diag=next(s for s in steps if s["name"]=="Collect additional independent compiler errors")
        assert diag["if"]=="${{ failure() && steps.west_build.outcome == 'failure' && contains(matrix.shield, 'eyelash_corne_left') }}"
        assert diag["timeout-minutes"]==3
        assert steps.index(build)<steps.index(diag)<steps.index(verify)
        assert workflow["jobs"]["merge"]["needs"]=="build"
        # Stub only the CMake process to check actual shell control flow,
        # argument passing and diagnostic file creation. This is not ARM.
        bd=t/"build";bd.mkdir()
        fake=t/"bin";fake.mkdir()
        cm=fake/"cmake"
        write(cm,'#!/bin/sh\nprintf "%s\\n" "$@"\necho "fixture compiler error"\nexit 7\n')
        cm.chmod(0o755)
        env={**os.environ,"BUILD_DIR":str(bd),"PATH":str(fake)+os.pathsep+os.environ["PATH"]}
        def run():
            return subprocess.run(["sh","-e","-c",diag["run"]],env=env,capture_output=True,text=True)
        r=run()
        assert r.returncode==0 and "No configured Ninja build" in r.stdout
        assert not (t/"build-dya-audit").exists()
        write(bd/"build.ninja","# fixture\n")
        r=run()
        assert r.returncode==7,r.stderr
        report=(t/"build-dya-audit/additional-compile-errors.txt").read_text()
        assert report.splitlines()[:5]==["--build",str(bd),"--","-k","0"],report
        assert "fixture compiler error" in report
        assert "original build remains failed" in r.stdout
    print("PASS: central TX=512, modeled Tap Dance TX assertion, post-build guard and failure-only compiler diagnostics")

if __name__=="__main__":
    test_tx_buffer_and_diagnostics()
    test_client_contract_git_eol();test_default_layer_port();test_linker_port();test_install();test_activity(False);test_activity(True);test_rpc();test_workflow()
