#!/usr/bin/env python3
"""Local extensions for the V16.4-proven Custom RPC base."""
import hashlib
import json
import difflib
from pathlib import Path
import re
import subprocess

ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/"dya/v17"
def require(ok,message):
    if not ok: raise RuntimeError(message)
# Explicit inventory: never silently accept missing protobuf files.
REQUIRED_SCHEMAS = (
    "zmk/runtime_sensor_rotate/runtime_sensor_rotate.proto",
    "zmk/runtime_sensor_rotate/runtime_sensor_rotate.options",
    "zmk/ble_management/ble_management.proto",
    "zmk/ble_management/ble_management.options",
)
def schema_files():
    result = []
    for name in REQUIRED_SCHEMAS:
        path = SRC / "proto" / name
        require(path.is_file() and path.stat().st_size > 0,
                "Missing V17 schema: " + str(path.relative_to(ROOT)) +
                ". Check .gitignore and commit the file before pushing.")
        result.append(path)
    return result

def once(s,old,new):
    require(s.count(old)==1,"V17 anchor changed: "+old[:100])
    return s.replace(old,new,1)
def sha(data):
    return hashlib.sha256(data).hexdigest()
def stock_file(zmk,stock,rel):
    p=zmk/rel
    original=subprocess.check_output(["git","-C",str(zmk),"show",stock+":"+rel])
    require(p.read_bytes()==original,"Unreviewed stock source: "+rel)
    return original.decode("utf-8")
def patch_sensor_common(source):
    require("corne_encoder_apply_override(" not in source,"V17 patch_sensor_common already installed")
    source=once(source,'#include "behavior_sensor_rotate_common.h"\n',
        '#include "behavior_sensor_rotate_common.h"\n#include <zmk/studio/corne_studio_v17.h>\n')
    source=once(source,"    int triggers = data->triggers[sensor_index][event.layer];\n",
        "    int triggers = data->triggers[sensor_index][event.layer];\n"
        "    bool corne_clockwise = triggers > 0;\n")
    source=once(source,'    LOG_DBG("Sensor binding: %s", binding->behavior_dev);\n',
        '    uint32_t corne_tap_ms = cfg->tap_ms;\n'
        '    corne_encoder_apply_override(binding, event.layer, sensor_index, corne_clockwise,\n'
        '                                 &triggered_binding, &corne_tap_ms);\n'
        '    LOG_DBG("Sensor binding: %s", binding->behavior_dev);\n')
    source=once(source,"zmk_behavior_queue_add(&event, triggered_binding, true, cfg->tap_ms);",
        "zmk_behavior_queue_add(&event, triggered_binding, true, corne_tap_ms);")
    return source
def patch_keymap(source):
    require("corne_encoder_stock_binding(" not in source,"V17 patch_keymap already installed")
    source=once(source,"#include <zmk/keymap.h>\n",
        "#include <zmk/keymap.h>\n#include <zmk/studio/corne_studio_v17.h>\n")
    return once(source,"#if ZMK_KEYMAP_HAS_SENSORS\nint zmk_keymap_sensor_event(",
        "#if ZMK_KEYMAP_HAS_SENSORS\n"
        "const struct zmk_behavior_binding *corne_encoder_stock_binding(uint32_t layer,uint32_t sensor) {\n"
        "    if (layer>=ZMK_KEYMAP_LAYERS_LEN || sensor>=ZMK_KEYMAP_SENSORS_LEN) return NULL;\n"
        "    return &zmk_sensor_keymap[layer][sensor];\n}\n\n"
        "int zmk_keymap_sensor_event(")
def patch_endpoints(source):
    require("corne_preferred_transport(" not in source,"V17 patch_endpoints already installed")
    source=once(source,"#include <zmk/endpoints.h>\n",
        "#include <zmk/endpoints.h>\n#include <zmk/studio/corne_studio_v17.h>\n")
    return once(source,"struct zmk_endpoint_instance zmk_endpoints_selected(void) { return current_instance; }",
        "enum zmk_transport corne_preferred_transport(void) { return preferred_transport; }\n"
        "struct zmk_endpoint_instance zmk_endpoints_selected(void) { return current_instance; }")
def patch_split_getter(source):
    require("corne_split_peer_connected(" not in source,"V17 patch_split_getter already installed")
    # The V15 split patch already defines the slot state and absence test.
    # This function only exposes connected status; no changes to it.
    source=once(source,"bool corne_split_sleep_peer_absent(void);\n",
        "bool corne_split_sleep_peer_absent(void);\n"
        "bool corne_split_peer_connected(void);\n")
    return once(source,"bool corne_split_sleep_peer_absent(void) {\n"
        "    return peripherals[0].state == PERIPHERAL_SLOT_STATE_OPEN;\n}\n",
        "bool corne_split_sleep_peer_absent(void) {\n"
        "    return peripherals[0].state == PERIPHERAL_SLOT_STATE_OPEN;\n}\n"
        "bool corne_split_peer_connected(void) {\n"
        "    return peripherals[0].state == PERIPHERAL_SLOT_STATE_CONNECTED;\n}\n")
def install(base,audit,stock):
    schemas = schema_files()
    zmk=base/"zmk"
    messages=base/"modules/msgs/zmk-studio-messages"
    # Existing install already checked all other V15 source hashes. Here
    # allow only explicit files and append the audit diff before writing.
    edits={}
    def add(rel,new):
        path=zmk/rel
        require(path.is_file(),"Missing source: "+rel)
        edits[path]=new.encode()
    rel="app/src/behaviors/behavior_sensor_rotate_common.c"
    add(rel,patch_sensor_common(stock_file(zmk,stock,rel)))
    rel="app/src/endpoints.c"
    add(rel,patch_endpoints(stock_file(zmk,stock,rel)))
    rel="app/src/keymap.c"
    keymap=(zmk/rel).read_text()
    require(keymap.count("CORNE_DYA_READ_ONLY_ACCESSORS_V16")==1,"Missing V16.4 accessors")
    add(rel,patch_keymap(keymap))
    rel="app/src/split/bluetooth/central.c"
    split=(zmk/rel).read_text()
    require("CORNE_SLEEP_LINK_V11" in split,"Missing verified V15 split patch")
    add(rel,patch_split_getter(split))
    # Extend the already-working app nanopb generation. Same target,
    # same RELPATH, same headers as Custom RPC. No new module/CMake order.
    rel="app/CMakeLists.txt"
    cmake=(zmk/rel).read_text()
    anchor="                        ${ZEPHYR_ZMK_STUDIO_MESSAGES_MODULE_DIR}/proto/zmk/custom.proto\n"
    additions="".join("                        ${ZEPHYR_ZMK_STUDIO_MESSAGES_MODULE_DIR}/proto/"+
                        name+".proto\n" for name in (
                        "zmk/runtime_sensor_rotate/runtime_sensor_rotate",
                        "zmk/ble_management/ble_management"))
    add(rel,once(cmake,anchor,anchor+additions))
    rel="app/src/studio/CMakeLists.txt"
    cmake=(zmk/rel).read_text()
    add(rel,once(cmake,"target_sources(app PRIVATE custom_subsystem.c)\n",
        "target_sources(app PRIVATE custom_subsystem.c)\n"
        "target_sources(app PRIVATE corne_encoder_rpc.c corne_ble_rpc.c)\n"))
    for filename in ("corne_encoder_rpc.c","corne_ble_rpc.c","corne_encoder_policy.h"):
        path=zmk/"app/src/studio"/filename
        require(not path.exists(),"Existing V17 file: "+filename)
        edits[path]=(SRC/filename).read_bytes()
    header=zmk/"app/include/zmk/studio/corne_studio_v17.h"
    require(not header.exists(),"Existing V17 header")
    edits[header]=(SRC/header.name).read_bytes()
    for f in schemas:
        path=messages/"proto"/f.relative_to(SRC/"proto")
        require(not path.exists(),"Existing extension schema: "+str(path))
        edits[path]=f.read_bytes()
    report=[]
    diff=[]
    for path,after in edits.items():
        before=path.read_bytes() if path.exists() else b""
        name=path.relative_to(base).as_posix()
        report.append({"path":name,"before":sha(before),"after":sha(after)})
        diff.extend(difflib.unified_diff(before.decode().splitlines(keepends=True),
                        after.decode().splitlines(keepends=True),fromfile="a/"+name,tofile="b/"+name))
    (audit/"v17-studio-local.patch").write_text("".join(diff))
    (audit/"v17-studio-local.json").write_text(json.dumps(report,indent=2)+"\n")
    for path,after in edits.items():
        path.parent.mkdir(parents=True,exist_ok=True)
        path.write_bytes(after)
    print("V17 local encoder and BLE management installed; V15 power/scan/transport preserved")
    return report
