#!/usr/bin/env python3
"""Install DYA runtime modules on the integrated Corne V20 source tree.

V18.5 compatibility and exact client protobuf checks remain unchanged.
The hardware phase already installed the final power implementation.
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
        row["schema_candidates"]=[]
        # The Default Layer rewrite may store its RPC schema under src/.
        # No test fixtures or arbitrary files outside the module are used.
        roots=[module/"proto"]
        if spec["module"]=="zmk-feature-default-layer":
            roots.append(module/"src")
        candidates=sorted({p for root in roots for p in root.rglob("*.proto")
                           if not {"test","tests","fixtures"} & set(p.relative_to(module).parts)})
        for proto in candidates:
            entry={"path":proto.relative_to(module).as_posix()}
            row["schema_candidates"].append(entry)
            try:
                actual=contract(proto.read_text(encoding="utf-8"))
                if actual==expected:
                    matches.append(proto)
                    entry["matches"]=True
                else:
                    entry["matches"]=False
                    entry["missing_declarations"]=[r for r in expected if r not in actual][:12]
                    entry["extra_declarations"]=[r for r in actual if r not in expected][:12]
            except RuntimeError as exc:
                entry["parse_error"]=str(exc)
        evidence.write_text(json.dumps(report,indent=2)+"\n")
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


def port_default_layer_source(source):
    """Port confirmed API differences to ZMK v0.3.0, not the whole v4 API.

    The newer layer locking argument has no equivalent in 0.3.0.
    Only the observed persistent (true) calls using a layer-index lookup
    are translated. Unknown call shapes are left to the real compiler.
    """
    protected=r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\''
    parts=re.split("("+protected+")",source,flags=re.S)
    counts={"endpoint":0,"activate":0,"deactivate":0}
    for i in range(0,len(parts),2):
        code=parts[i]
        code,n=re.subn(r'\bzmk_endpoint_get_selected(?=\s*\(\s*\))',
                       'zmk_endpoints_selected',code)
        counts["endpoint"]+=n
        for op in ("activate","deactivate"):
            pattern=(r'\bzmk_keymap_layer_'+op+
                     r'(\s*\(\s*zmk_keymap_layer_index_to_id\s*\(\s*[A-Za-z_]\w*\s*\))'
                     r'\s*,\s*true\s*\)')
            code,n=re.subn(pattern,lambda m:"zmk_keymap_layer_"+op+m[1]+")",code)
            counts[op]+=n
        parts[i]=code
    return "".join(parts),counts

def default_layer_edits(base):
    # Confirm the target signatures from the actual dependency checkout.
    zmk=base/"zmk/app/include/zmk"
    endpoint_h=(zmk/"endpoints.h").read_text()
    keymap_h=(zmk/"keymap.h").read_text()
    require(re.search(r'\bzmk_endpoints_selected\s*\(\s*void\s*\)\s*;',endpoint_h),
            "ZMK 0.3.0 endpoint getter signature not found")
    for op in ("activate","deactivate"):
        require(re.search(r'\bzmk_keymap_layer_'+op+
                r'\s*\(\s*zmk_keymap_layer_id_t\s+\w+\s*\)\s*;',keymap_h),
                "Unexpected ZMK 0.3.0 layer API: "+op)
    module=base/"modules/zmk-feature-default-layer"
    require((module/"src/default_layer.c").is_file(),"Default Layer source missing")
    edits={}
    for path in sorted((module/"src").rglob("*")):
        if not path.is_file() or path.suffix not in (".c",".h"): continue
        raw=path.read_bytes()
        source=raw.decode("utf-8")
        updated,counts=port_default_layer_source(source)
        if updated!=source:
            edits[path]=updated.encode("utf-8")
            print("Default Layer 0.3.0 compatibility:",path.relative_to(module),counts)
    return edits

def activity_source():
    """The maintained activity source already includes the V18 runtime policy."""
    return (ROOT/"patches/activity_v8.c").read_bytes()

def power_sources(base):
    """Final sources installed once in the hardware phase.

    The widget's timeout-sync call is inside the pre-existing central-only
    #if guard. Both shields use the same source; the peripheral never
    compiles or links that call.
    """
    zmk=base/"zmk"
    widget=base/"zmk-ws2812-driver/src"
    return {
        zmk/"app/src/activity.c":activity_source(),
        widget/"behaviors/behavior_ws2812_activity_sync.c":
            (ROOT/"patches/behavior_ws2812_activity_sync_v8.c").read_bytes(),
        widget/"widget.c":(ROOT/"patches/ws2812_widget.c").read_bytes(),
        zmk/"app/src/corne_v18_activity.inc":(SRC/"corne_v18_activity.inc").read_bytes(),
        zmk/"app/include/zmk/corne_v18_limits.h":(SRC/"corne_v18_limits.h").read_bytes(),
    }

def verify(base,central,extended=False):
    for path,data in power_sources(base).items():
        if extended and path==base/"zmk-ws2812-driver/src/widget.c":
            from install_v21_extended import extend_widget
            from install_v22 import flash_widget
            from install_v28_2 import patch_widget
            data=patch_widget(flash_widget(extend_widget(data.decode())),
                              "left" if central else "right").encode()
        require(path.is_file() and path.read_bytes()==data,
                "V20 integrated power source mismatch: "+str(path))
    print("V20 integrated activity, widget and runtime limits verified; no second source rewrite")

def config_revision(checkout=ROOT):
    """Read the actual checked-out revision inside a GitHub Actions container.

    actions/checkout may have a different HOME and UID from later shell
    steps. Trust only this explicit configuration checkout for this Git
    invocation; do not change global Git configuration or dependency trust.
    """
    checkout=Path(checkout).resolve(strict=True)
    revision=subprocess.check_output(
        ["git","-c","safe.directory="+str(checkout),"-C",str(checkout),
         "rev-parse","--verify","HEAD^{commit}"],text=True).strip()
    require(re.fullmatch(r"[0-9a-f]{40}",revision),"Invalid configuration revision")
    return revision

def version_header(revision):
    require(isinstance(revision,str) and re.fullmatch(r"[0-9a-f]{40}",revision),
            "Expected a full Git revision for the Corne configuration")
    # The existing protobuf fields each hold 40 bytes. Do not change the
    # protocol, settings schema, or transmit any additional RPC message.
    return ('#pragma once\n'
            '#define CORNE_CONFIG_VERSION "Corne V39.2 '+revision[:12]+'"\n'
            '#define CORNE_MODULE_VERSION "Corne V39.2"\n').encode("ascii")

def install(base,audit,central,compatibility_plan=None,revision=None):
    inventory()
    audit.mkdir(parents=True,exist_ok=True)
    verify(base,central)
    # No writes to already installed hardware/power sources.
    edits={}
    if central:
        build_header=version_header(revision)
        validate_modules(base,audit)
        # No global shim or replacement of stock ZMK layer/endpoint functions.
        edits.update(default_layer_edits(base))
        # Inspect the real Zephyr API and all six module CMake registrations.
        # Preserve actual linker scripts; only port verified ROM iterables.
        from port_v18_linker import plan as linker_plan
        edits.update(linker_plan(base,[m["module"] for m in MODULES],audit))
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
                          ("ZMK_DEFAULT_LAYER_MAX_INDEX","1"),
                          ("ZMK_DEFAULT_LAYER_OS_DETECTION","y")):
            require(re.search(r"(?m)^config\s+"+opt+r"\s*$",k),
                    "Default Layer branch missing Kconfig: "+opt)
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
        header=zmk/"app/src/studio/corne_build_version.h"
        require(not header.exists(),"Unexpected build version header collision")
        edits[header]=build_header
    if central and compatibility_plan is not None:
        edits.update(compatibility_plan(base,edits))
    report=[]
    for dest,data in edits.items():
        report.append({"path":str(dest.relative_to(base)),
                       "before":sha(dest.read_bytes()) if dest.exists() else None,
                       "after":sha(data)})
    # Keep the existing audit filename for compatibility with prior tools.
    (audit/"v18-source-changes.json").write_text(json.dumps(report,indent=2)+"\n")
    (audit/"v20-integrated-sources.json").write_text(json.dumps({
        "release":"V20","role":"left" if central else "right",
        "config_revision":revision,
        "sources":{str(path.relative_to(base)):sha(data)
                   for path,data in power_sources(base).items()}
    },indent=2)+"\n")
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
    ap.add_argument("--extended",action="store_true")
    args=ap.parse_args()
    central=args.role=="left"
    from port_v18_5 import plan as compat_plan, verify as compat_verify
    revision=config_revision()
    if args.verify:
        verify(args.base,central,args.extended)
    else:
        install(args.base,args.audit,central,compatibility_plan=compat_plan,revision=revision)
    if central:
        compat_verify(args.base)
        header=args.base/"zmk/app/src/studio/corne_build_version.h"
        require(header.read_bytes()==version_header(revision),"V20 build version mismatch")
