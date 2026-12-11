#!/usr/bin/env python3
"""Install the V18 candidate without replacing the V15 power implementation.

The runtime-feature repositories are checked against the exact DYA client
protobuf contracts before being enabled. No silent fallback to another ZMK.
"""
import argparse
import hashlib
import json
import re
import subprocess
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/"dya/v18"
MODULES=json.loads((SRC/"modules.json").read_text())
LOCAL_SCHEMAS=("zmk/settings/core","zmk/device_info/device_info")
def require(ok,message):
    if not ok: raise RuntimeError(message)
def sha(data):
    return hashlib.sha256(data).hexdigest()
def protocol_sha256(data):
    # Git on Windows may commit CRLF text as LF. Normalize ONLY that
    # representation, not whitespace, comments, BOM or protobuf fields.
    return sha(data.replace(b"\r\n",b"\n"))

def verify_client_contract(path,spec):
    require(path.is_file(),"Missing exact client contract: "+spec["contract"])
    actual=protocol_sha256(path.read_bytes())
    require(actual==spec["sha256_lf"],
            "Modified exact client contract: "+spec["contract"]+
            " (LF-normalized SHA256 expected "+spec["sha256_lf"]+
            ", actual "+actual+")")
    return contract(path.read_text(encoding="utf-8"))

def once(s,old,new):
    require(s.count(old)==1,"Unexpected V18 source anchor: "+old[:100])
    return s.replace(old,new,1)

def contract(text):
    # Exact declaration semantics; ignore comments, whitespace and order
    # of declarations. Reject unsupported tokens rather than comparing
    # only package names or a subset of fields.
    text=re.sub(r"/\*.*?\*/|//[^\n]*","",text,flags=re.S)
    pattern=r'"(?:\\.|[^"\\])*"|[A-Za-z_][A-Za-z_0-9.]*|-?\d+|[{};=,]'
    require(not re.sub(pattern+r"|\s+","",text),"Unsupported protobuf token")
    scope=[]; stmt=[]; rows=[]
    for tok in re.findall(pattern,text):
        if tok=="{":
            require(len(stmt)==2 and stmt[0] in ("message","enum","oneof"),
                    "Unsupported protobuf scope")
            scope.append(tuple(stmt)); rows.append(("block",tuple(scope),()))
            stmt=[]
        elif tok=="}":
            require(scope and not stmt,"Malformed protobuf scope")
            scope.pop()
        elif tok==";":
            require(bool(stmt),"Empty protobuf declaration")
            rows.append(("statement",tuple(scope),tuple(stmt)));stmt=[]
        else: stmt.append(tok)
    require(not scope and not stmt,"Incomplete protobuf contract")
    return sorted(rows)

def inventory():
    for spec in MODULES:
        p=ROOT/spec["contract"]
        verify_client_contract(p,spec)
    for name in LOCAL_SCHEMAS:
        for suffix in (".proto",".options"):
            p=SRC/"proto"/(name+suffix)
            require(p.is_file() and p.stat().st_size>0,"Missing local schema: "+str(p))

def git(path,*args):
    return subprocess.check_output(["git","-C",str(path),*args],text=True).strip()

def validate_modules(base,audit):
    """Gather source evidence before compatibility checks; never import
    a donor's west.yml, core activity, BLE or split implementation."""
    report=[]
    evidence=audit/"v18-dependencies.json"
    for spec in MODULES:
        module=base/"modules"/spec["module"]
        require((module/"Kconfig").is_file(),"Missing module: "+spec["module"])
        row={"module":spec["module"],"commit":git(module,"rev-parse","HEAD"),
             "contract":spec["contract"]}
        report.append(row)
        evidence.write_text(json.dumps(report,indent=2)+"\n")
        expected=verify_client_contract(ROOT/spec["contract"],spec)
        matches=[]
        for proto in sorted((module/"proto").rglob("*.proto")):
            try:
                if contract(proto.read_text())==expected: matches.append(proto)
            except RuntimeError:
                continue
        require(len(matches)==1,
                "V18 module contract mismatch: "+spec["module"]+
                " (need exactly one matching client schema; inspect source-evidence)")
        row["matched_proto"]=matches[0].relative_to(module).as_posix()
        row["proto_sha256"]=sha(matches[0].read_bytes())
        kconfig=(module/"Kconfig").read_text()
        if spec["kconfig"]:
            require(re.search(r"(?m)^config\s+"+spec["kconfig"]+r"\s*$",kconfig),
                    "Missing Kconfig: "+spec["kconfig"])
        pattern=r"ZMK_RPC_CUSTOM_SUBSYSTEM\s*\(\s*"+re.escape(spec["subsystem"])+r"\s*,"
        require(any(re.search(pattern,p.read_text(errors="replace"))
                    for p in (module/"src").rglob("*.c")),
                "Missing actual RPC registration: "+spec["subsystem"])
        evidence.write_text(json.dumps(report,indent=2)+"\n")
    return report

def activity_source():
    s=(ROOT/"patches/activity_v8.c").read_text()
    s=once(s,"#include <errno.h>\n","#include <errno.h>\n#include <string.h>\n"
        "#include <zephyr/settings/settings.h>\n#include <zmk/corne_v18_limits.h>\n")
    s=once(s,"#define MAX_IDLE_MS CONFIG_ZMK_IDLE_TIMEOUT\n"
             "#define MAX_SLEEP_MS CONFIG_ZMK_IDLE_SLEEP_TIMEOUT\n",
             '#include "corne_v18_activity.inc"\n')
    s=once(s,"if (is_usb_power_present() || atomic_get(&activity_epoch) != epoch ||",
             "if (is_usb_power_present() || atomic_get(&corne_limits_writing) || "
             "atomic_get(&activity_epoch) != epoch ||")
    s=once(s,"return !atomic_get(&manual_pending) && inactive_ms() >= MAX_SLEEP_MS;",
             "return !atomic_get(&manual_pending) && "
             "corne_v18_sleep_due(corne_v18_get_limits(),inactive_ms());")
    # This is evaluated outside the final IRQ lock in recover_aborted_sleep.
    # A pair snapshot avoids mixing two updates.
    s=once(s,"if (inactive_ms() <= MAX_IDLE_MS) {\n        (void)set_state(ZMK_ACTIVITY_ACTIVE);\n    }",
             "if (!corne_v18_idle_due(corne_v18_get_limits(),inactive_ms())) {\n"
             "        (void)set_state(ZMK_ACTIVITY_ACTIVE);\n    }")
    s=once(s,"uint32_t inactivity = inactive_ms();\n    irq_unlock(key);",
             "uint32_t inactivity = inactive_ms();\n"
             "    struct corne_v18_limits limits=corne_limits;\n"
             "    bool limits_writing=atomic_get(&corne_limits_writing)!=0;\n"
             "    irq_unlock(key);\n"
             "    if (limits_writing) return;")
    s=once(s,"(manual || inactivity >= MAX_SLEEP_MS)",
             "(manual || corne_v18_sleep_due(limits,inactivity))")
    s=once(s,"if (inactivity > MAX_IDLE_MS && inactive_ms() > MAX_IDLE_MS) {\n"
             "        (void)set_state(ZMK_ACTIVITY_IDLE);\n"
             "        if (inactive_ms() <= MAX_IDLE_MS) {\n"
             "            (void)set_state(ZMK_ACTIVITY_ACTIVE);\n"
             "        }\n"
             "    }",
             "if (corne_v18_idle_due(limits,inactivity) &&\n"
             "        corne_v18_idle_due(corne_v18_get_limits(),inactive_ms())) {\n"
             "        (void)set_state(ZMK_ACTIVITY_IDLE);\n"
             "        if (!corne_v18_idle_due(corne_v18_get_limits(),inactive_ms())) {\n"
             "            (void)set_state(ZMK_ACTIVITY_ACTIVE);\n"
             "        }\n"
             "    } else if (zmk_activity_get_state()==ZMK_ACTIVITY_IDLE &&\n"
             "               !corne_v18_idle_due(corne_v18_get_limits(),inactive_ms())) {\n"
             "        (void)set_state(ZMK_ACTIVITY_ACTIVE);\n"
             "    }")
    require("MAX_IDLE_MS" not in s and "MAX_SLEEP_MS" not in s,"Stale fixed timeout")
    return s.encode()

def sync_source():
    s=(ROOT/"patches/behavior_ws2812_activity_sync_v8.c").read_text()
    s=once(s,"#include <zmk/behavior.h>\n",
            "#include <zmk/behavior.h>\n#include <zmk/corne_v18_limits.h>\n")
    anchor="    ARG_UNUSED(event);\n\n    /* param1 = 0"
    s=once(s,anchor,
           "    ARG_UNUSED(event);\n"
           "    if (binding->param1 & CORNE_V18_SYNC_TAG) {\n"
           "#if IS_ENABLED(CONFIG_ZMK_SPLIT) && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)\n"
           "        if (corne_activity_remote_allowed()) {\n"
           "            (void)corne_v18_receive_limits(binding->param1,binding->param2);\n"
           "        }\n"
           "#endif\n"
           "        return ZMK_BEHAVIOR_OPAQUE;\n"
           "    }\n\n    /* param1 = 0")
    return s.encode()

def widget_source(central):
    original=(ROOT/"patches/ws2812_widget.c").read_bytes()
    if not central: return original
    s=original.decode()
    s=once(s,"void corne_right_layers_resync(void);\nvoid corne_right_layers_resync(void) {",
             "void corne_v18_schedule_sync(void);\n"
             "void corne_right_layers_resync(void);\nvoid corne_right_layers_resync(void) {\n"
             "    corne_v18_schedule_sync();")
    return s.encode()

def transformed(base,central):
    zmk=base/"zmk"
    widget=base/"zmk-ws2812-driver/src"
    return {
        zmk/"app/src/activity.c":activity_source(),
        widget/"behaviors/behavior_ws2812_activity_sync.c":sync_source(),
        widget/"widget.c":widget_source(central),
        zmk/"app/src/corne_v18_activity.inc":(SRC/"corne_v18_activity.inc").read_bytes(),
        zmk/"app/include/zmk/corne_v18_limits.h":(SRC/"corne_v18_limits.h").read_bytes(),
    }
def verify(base,central):
    for path,data in transformed(base,central).items():
        require(path.is_file() and path.read_bytes()==data,"V18 power source mismatch: "+str(path))
    print("V18 power source transformation verified exactly; original sleep/PM path retained")

def install(base,audit,central):
    inventory()
    audit.mkdir(parents=True,exist_ok=True)
    edits=transformed(base,central)
    original={
        base/"zmk/app/src/activity.c":ROOT/"patches/activity_v8.c",
        base/"zmk-ws2812-driver/src/behaviors/behavior_ws2812_activity_sync.c":
            ROOT/"patches/behavior_ws2812_activity_sync_v8.c",
        base/"zmk-ws2812-driver/src/widget.c":ROOT/"patches/ws2812_widget.c",
    }
    for dest,source in original.items():
        require(dest.read_bytes()==source.read_bytes(),"Unexpected pre-V18 power source: "+str(dest))
    # New files are allowed to remain from a cached dependency checkout only
    # when they are byte-identical to this release.
    for dest,data in edits.items():
        if dest not in original:
            require(not dest.exists() or dest.read_bytes()==data,"Unexpected V18 file: "+str(dest))
    if central:
        validate_modules(base,audit)
        zmk=base/"zmk"
        messages=base/"modules/msgs/zmk-studio-messages"
        # Keep the user's behavior settings-table mapping. Some upstream
        # examples recommend CRC16; silently changing it is not a migration.
        conf=base/"config/eyelash_corne.conf"
        settings=conf.read_text()
        require("CONFIG_ZMK_BEHAVIOR_LOCAL_ID_TYPE_CRC16=y" not in settings,
                "Refusing behavior local-ID migration")
        keymap=base/"config/eyelash_corne.keymap"
        require(keymap.read_bytes()==(ROOT/"config/eyelash_corne.keymap").read_bytes(),
                "Unexpected isolated keymap")
        extra=""
        for feature in ("runtime_macro","runtime_tapdance","default_layer"):
            module=base/"modules"/("zmk-feature-"+feature.replace("_","-"))
            dtsi=module/"dts/behaviors"/(feature+".dtsi")
            require(dtsi.is_file(),"Missing official behavior definition: "+str(dtsi))
            extra+="#include <behaviors/"+feature+".dtsi>\n"
        edits[keymap]=once(keymap.read_text(),"#include <behaviors.dtsi>\n",
                           "#include <behaviors.dtsi>\n"+extra).encode()
        # The dedicated default-layer feature uses only the two actual base
        # layers. Never auto-activate transient symbol/number/service layers.
        k=(base/"modules/zmk-feature-default-layer/Kconfig").read_text()
        for opt,value in (("ZMK_DEFAULT_LAYER_STUDIO_RPC","y"),
                          ("ZMK_DEFAULT_LAYER_MIN_INDEX","0"),
                          ("ZMK_DEFAULT_LAYER_MAX_INDEX","1")):
            if re.search(r"(?m)^config\s+"+opt+r"\s*$",k):
                settings+="\nCONFIG_"+opt+"="+value+"\n"
        edits[conf]=settings.encode()
        # Zephyr 3.5 Kconfiglib may lack configdefault; the V18 matrix already
        # explicitly allocates 4096 bytes. Port only the known default rule.
        kpath=base/"modules/zmk-feature-custom-settings/Kconfig"
        ks=kpath.read_text()
        if "configdefault MAIN_STACK_SIZE" in ks:
            ks=once(ks,"configdefault MAIN_STACK_SIZE\n    default 2048\n",
                    "# Corne V18 explicitly sets MAIN_STACK_SIZE=4096.\n")
            edits[kpath]=ks.encode()
        require("configdefault" not in re.sub(r"(?m)^\s*#.*$","",ks),
                "Unreviewed custom settings Kconfig extension")
        cmake=zmk/"app/CMakeLists.txt"
        anchor="                        ${ZEPHYR_ZMK_STUDIO_MESSAGES_MODULE_DIR}/proto/zmk/custom.proto\n"
        additions="".join("                        ${ZEPHYR_ZMK_STUDIO_MESSAGES_MODULE_DIR}/proto/"+name+".proto\n"
                          for name in LOCAL_SCHEMAS)
        edits[cmake]=once(cmake.read_text(),anchor,anchor+additions).encode()
        cmake=zmk/"app/src/studio/CMakeLists.txt"
        anchor="target_sources(app PRIVATE corne_encoder_rpc.c corne_ble_rpc.c)\n"
        edits[cmake]=once(cmake.read_text(),anchor,anchor+
                   "target_sources(app PRIVATE corne_v18_settings_rpc.c corne_v18_info_rpc.c)\n").encode()
        for name in LOCAL_SCHEMAS:
            for suffix in (".proto",".options"):
                src=SRC/"proto"/(name+suffix)
                dest=messages/"proto"/(name+suffix)
                require(not dest.exists(),"Unexpected local proto collision: "+str(dest))
                edits[dest]=src.read_bytes()
        for name in ("corne_v18_settings_rpc.c","corne_v18_info_rpc.c"):
            dest=zmk/"app/src/studio"/name
            require(not dest.exists(),"Unexpected local RPC collision: "+str(dest))
            edits[dest]=(SRC/name).read_bytes()
    report=[]
    for dest,data in edits.items():
        report.append({"path":str(dest.relative_to(base)),
                       "before":sha(dest.read_bytes()) if dest.exists() else None,
                       "after":sha(data)})
    (audit/"v18-source-changes.json").write_text(json.dumps(report,indent=2)+"\n")
    for dest,data in edits.items():
        dest.parent.mkdir(parents=True,exist_ok=True)
        dest.write_bytes(data)
    verify(base,central)

if __name__=="__main__":
    ap=argparse.ArgumentParser()
    ap.add_argument("--base",type=Path,required=True)
    ap.add_argument("--audit",type=Path,required=True)
    ap.add_argument("--role",choices=("left","right"),required=True)
    ap.add_argument("--verify",action="store_true")
    args=ap.parse_args()
    if args.verify: verify(args.base,args.role=="left")
    else: install(args.base,args.audit,args.role=="left")
