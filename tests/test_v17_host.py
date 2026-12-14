#!/usr/bin/env python3
import importlib.util
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import yaml
from v17_proto_fixture import make_header
ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/"dya/v17"
FIX=ROOT/"tests/fixtures/v17"
def put(path,data):
    path.parent.mkdir(parents=True,exist_ok=True)
    path.write_text(data)
def load_install():
    spec=importlib.util.spec_from_file_location("install_v17_studio",ROOT/"scripts/install_v17_studio.py")
    mod=importlib.util.module_from_spec(spec);spec.loader.exec_module(mod);return mod
def test_rpc():
    mod=load_install()
    schemas=mod.schema_files()
    if (ROOT/".git").exists():
        for schema in schemas:
            subprocess.run(["git","-C",str(ROOT),"ls-files","--error-unmatch",
                            "--",schema.relative_to(ROOT).as_posix()],
                           check=True,capture_output=True,text=True)
    with tempfile.TemporaryDirectory() as tmp:
        t=Path(tmp)
        for header in ("zephyr/kernel.h","zephyr/device.h","zephyr/devicetree.h",
                       "zephyr/settings/settings.h","zephyr/sys/util.h","zephyr/logging/log.h",
                       "zephyr/bluetooth/addr.h","drivers/behavior.h","zmk/keymap.h","zmk/sensors.h",
                       "zmk/studio/custom.h","zmk/studio/core.h","zmk/behavior.h","zmk/endpoints_types.h",
                       "zmk/endpoints.h","zmk/ble.h","pb_decode.h","pb_encode.h"):
            put(t/header,'#include "host_api.h"\n')
        put(t/"zmk/studio/corne_studio_v17.h",(SRC/"corne_studio_v17.h").read_text())
        for p in (p for p in schemas if p.suffix==".proto"):
            text=make_header(p.read_text(),p.with_suffix(".options").read_text())
            put(t/"proto"/p.relative_to(SRC/"proto").with_suffix(".pb.h"),text)
        for name in ("encoder","ble"):
            exe=t/name
            subprocess.run(["cc","-std=gnu11","-Wall","-Wextra","-Werror",
                "-I",str(t),"-I",str(FIX),"-I",str(SRC),str(FIX/f"test_{name}.c"),
                "-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
def test_patches():
    mod=load_install()
    key=(FIX/"audited_keymap.c").read_text()
    changed=mod.patch_keymap(key)
    assert changed.count("corne_encoder_stock_binding(")==1
    assert changed.count("zmk_keymap_sensor_event(")==key.count("zmk_keymap_sensor_event(")
    assert changed[changed.index("int zmk_keymap_sensor_event("):]==key[key.index("int zmk_keymap_sensor_event("):]
    # Only exact anchors from the upstream v0.3.0 files; no external
    # source replacements are used by this test or the installer.
    sensor='#include "behavior_sensor_rotate_common.h"\nvoid process(void) {\n    int triggers = data->triggers[sensor_index][event.layer];\n    LOG_DBG("Sensor binding: %s", binding->behavior_dev);\n    zmk_behavior_queue_add(&event, triggered_binding, true, cfg->tap_ms);\n    zmk_behavior_queue_add(&event, triggered_binding, false, 0);\n}\n'
    patched=mod.patch_sensor_common(sensor)
    assert "corne_clockwise = triggers > 0;" in patched
    assert "true, corne_tap_ms);" in patched and "false, 0);" in patched
    assert "corne_encoder_apply_override" in patched
    split='bool corne_split_sleep_peer_absent(void);\n\nbool corne_split_sleep_peer_absent(void) {\n    return peripherals[0].state == PERIPHERAL_SLOT_STATE_OPEN;\n}\n'
    assert "PERIPHERAL_SLOT_STATE_CONNECTED" in mod.patch_split_getter(split)
    endpoints='#include <zmk/endpoints.h>\nstruct zmk_endpoint_instance zmk_endpoints_selected(void) { return current_instance; }\n'
    assert "return preferred_transport;" in mod.patch_endpoints(endpoints)
    for fn,text in ((mod.patch_keymap,key),(mod.patch_sensor_common,sensor),
                    (mod.patch_split_getter,split),(mod.patch_endpoints,endpoints)):
        result=fn(text)
        try:fn(result)
        except RuntimeError:pass
        else:raise AssertionError("Duplicate patch accepted: "+fn.__name__)
    print("PASS: exact keymap and V0.3.0 patch anchors, duplicate-install rejection, original sensor event loop preserved")

    with tempfile.TemporaryDirectory() as tmp:
        base=Path(tmp); zmk=base/"zmk"; audit=base/"audit"
        audit.mkdir()
        put(zmk/"app/src/behaviors/behavior_sensor_rotate_common.c",sensor)
        put(zmk/"app/src/endpoints.c",endpoints)
        subprocess.run(["git","init","-q",str(zmk)],check=True)
        subprocess.run(["git","-C",str(zmk),"add","."],check=True)
        subprocess.run(["git","-C",str(zmk),"-c","user.name=Host test",
                        "-c","user.email=host@example.invalid","commit","-qm","stock fixtures"],check=True)
        stock=subprocess.check_output(["git","-C",str(zmk),"rev-parse","HEAD"],text=True).strip()
        put(zmk/"app/src/keymap.c",key)
        put(zmk/"app/src/split/bluetooth/central.c","/* CORNE_SLEEP_LINK_V11 */\n"+split)
        put(zmk/"app/CMakeLists.txt","  nanopb_generate_cpp(proto_srcs proto_hdrs RELPATH root\n"
            "                        ${ZEPHYR_ZMK_STUDIO_MESSAGES_MODULE_DIR}/proto/zmk/custom.proto\n  )\n")
        put(zmk/"app/src/studio/CMakeLists.txt",(FIX/"audited_studio_CMakeLists.txt").read_text())
        put(zmk/"app/src/activity.c","protected activity fixture\n")
        result=mod.install(base,audit,stock)
        assert len(result)==14,len(result)
        assert (zmk/"app/src/activity.c").read_text()=="protected activity fixture\n"
        for path in (SRC/"proto").rglob("*"):
            if path.is_file():
                assert (base/"modules/msgs/zmk-studio-messages/proto"/path.relative_to(SRC/"proto")).read_bytes()==path.read_bytes()
        cmake=(zmk/"app/CMakeLists.txt").read_text()
        assert "proto/zmk/runtime_sensor_rotate/runtime_sensor_rotate.proto" in cmake
        assert "proto/zmk/ble_management/ble_management.proto" in cmake
        assert (audit/"v17-studio-local.patch").is_file()
        assert (audit/"v17-studio-local.json").is_file()
        before={p:p.read_bytes() for p in (zmk/"app").rglob("*") if p.is_file()}
        try:mod.install(base,audit,stock)
        except RuntimeError:pass
        else:raise AssertionError("Repeated full installer accepted")
        assert all(p.read_bytes()==b for p,b in before.items())
    print("PASS: full V17 installer against audited keymap/Studio CMake and Git-pinned anchor fixtures")
def test_matrix():
    workflow=yaml.safe_load((ROOT/".github/workflows/build.yml").read_text())
    matrix=next(s["run"] for s in workflow["jobs"]["matrix"]["steps"] if s["name"]=="Fetch Build Matrix")
    manifest=yaml.safe_load((ROOT/"build.yaml").read_text())
    with tempfile.TemporaryDirectory() as tmp:
        t=Path(tmp)
        # The runner supplies yq; its JSON conversion is represented by a
        # fixture here. The actual shell, jq and DYA flags are executed.
        yq=t/"yq";yq.write_text("#!/bin/sh\ncat '"+str(t/"matrix.json")+"'\n");yq.chmod(0o755)
        (t/"matrix.json").write_text(json.dumps(manifest))
        env={**os.environ,"PATH":str(t)+os.pathsep+os.environ["PATH"],"GITHUB_ENV":str(t/"env")}
        subprocess.run(["sh","-e","-c",matrix],cwd=ROOT,env=env,check=True,capture_output=True,text=True)
        entries=json.loads((t/"env").read_text().strip().split("=",1)[1])["include"]
        names={e["artifact-name"] for e in entries}
        assert names=={"eyelash_corne_studio_left","eyelash_corne_right","settings_reset_left","settings_reset_right"}
        assert len(entries)==4
        expected_shields = {
            "eyelash_corne_studio_left": "eyelash_corne_left nice_view",
            "eyelash_corne_right": "eyelash_corne_right nice_view",
            "settings_reset_left": "settings_reset",
            "settings_reset_right": "settings_reset",
        }
        for e in entries:
            assert "profile" not in e
            assert e["shield"] == expected_shields[e["artifact-name"]]
            if "eyelash_corne_left" in e["shield"].split():
                assert "-DCONFIG_ZMK_FAST_KEYMAP=y" in e["cmake-args"]
                assert "-DCONFIG_ZMK_STUDIO_RPC_TX_BUF_SIZE=512" in e["cmake-args"]
            else:
                assert "ZMK_FAST_KEYMAP" not in e.get("cmake-args","")
                assert "ZMK_STUDIO_RPC_TX_BUF_SIZE" not in e.get("cmake-args","")
                if "eyelash_corne_right" in e["shield"].split():
                    assert "-DCONFIG_BT_CTLR_TX_PWR_DYNAMIC_CONTROL=y" in e["cmake-args"]
                    assert "-DCONFIG_INIT_STACKS=y" in e["cmake-args"]
                else:
                    assert not e.get("cmake-args")
    conf = (ROOT/"config/eyelash_corne.conf").read_text()
    assert "CONFIG_ZMK_DISPLAY=y" in conf.splitlines()
    assert "CONFIG_ZMK_BACKLIGHT=n" in conf.splitlines()
    dtsi = (ROOT/"boards/shields/eyelash_corne/eyelash_corne.dtsi").read_text()
    spi = dtsi.split("nice_view_spi: &spi0 {", 1)[1].split("};", 1)[0]
    assert 'status = "disabled"' not in spi
    assert 'cs-gpios = <&gpio0 6 GPIO_ACTIVE_HIGH>;' in spi
    assert 'status = "disabled"' in dtsi.split("&pwm0 {", 1)[1].split("};", 1)[0]
    verify = next(s["run"] for s in workflow["jobs"]["build"]["steps"]
                  if s["name"] == "Verify Corne power sources and split role")
    assert "for symbol in SHIELD_NICE_VIEW ZMK_DISPLAY DISPLAY LS0XX CORNE_DIRECT_DISPLAY;" in verify
    assert "for symbol in ZMK_BACKLIGHT LED_PWM;" in verify
    for s in workflow["jobs"]["build"]["steps"]:
        if s["name"] in ("Install DYA runtime features and verify integrated sources",
                          "Install V21 extensible controls"):
            assert "*eyelash_corne_left*) role=left" in s["run"]
            assert "*eyelash_corne_right*) role=right" in s["run"]
    assert "inputs.profile" not in (ROOT/".github/workflows/build.yml").read_text()
    for job in workflow["jobs"].values():
        for s in job.get("steps",[]):
            if "run" in s:
                subprocess.run(["sh","-n"],input=re.sub(r"\$\{\{.*?\}\}","stub",s["run"]),text=True,check=True)
    print("PASS: automatic four-UF2 matrix, no user-facing profile choice, workflow syntax")

def test_git_schema_checkout():
    mod=load_install()
    schemas=mod.schema_files()
    with tempfile.TemporaryDirectory() as tmp:
        source=Path(tmp)/"source"
        source.mkdir()
        (source/".gitignore").write_bytes((ROOT/".gitignore").read_bytes())
        for schema in schemas:
            dest=source/schema.relative_to(ROOT)
            dest.parent.mkdir(parents=True,exist_ok=True)
            dest.write_bytes(schema.read_bytes())
        put(source/"zmk/should_not_be_tracked.txt","dependency checkout\n")
        subprocess.run(["git","init","-q",str(source)],check=True)
        subprocess.run(["git","-C",str(source),"add","--all"],check=True)
        tracked=set(subprocess.check_output(["git","-C",str(source),"ls-files"],text=True).splitlines())
        expected={f.relative_to(ROOT).as_posix() for f in schemas}
        assert expected<=tracked,sorted(expected-tracked)
        assert "zmk/should_not_be_tracked.txt" not in tracked
        subprocess.run(["git","-C",str(source),"-c","user.name=Host test",
                        "-c","user.email=host@example.invalid","commit","-qm","schema fixture"],check=True)
        clean=Path(tmp)/"clean"
        subprocess.run(["git","clone","-q",str(source),str(clean)],check=True)
        for schema in schemas:
            assert (clean/schema.relative_to(ROOT)).read_bytes()==schema.read_bytes()
        assert not (clean/"zmk").exists()
        saved_src,saved_root=mod.SRC,mod.ROOT
        try:
            mod.ROOT=clean
            mod.SRC=clean/"dya/v17"
            assert len(mod.schema_files())==4
            victim=mod.schema_files()[0]
            victim.unlink()
            try:
                mod.schema_files()
            except RuntimeError as exc:
                assert "Missing V17 schema" in str(exc) and victim.name in str(exc)
            else:
                raise AssertionError("Missing schema not detected")
        finally:
            mod.SRC,mod.ROOT=saved_src,saved_root
    print("PASS: git add and clean checkout keep all four schemas; root ZMK ignored; missing schema rejected")

if __name__=="__main__":
    test_git_schema_checkout();test_rpc();test_patches();test_matrix()
