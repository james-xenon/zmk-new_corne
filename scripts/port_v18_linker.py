#!/usr/bin/env python3
"""Narrow backport of ROM_SECTIONS for Zephyr 3.5 iterable ROM sections.

The target Zephyr API and the actual linker snippets are inspected first.
No changes to Zephyr core/linker templates, section bodies or RAM placement.
"""
import difflib
import hashlib
import json
import re
from pathlib import Path

def require(ok,message):
    if not ok: raise RuntimeError(message)

def digest(data):
    return hashlib.sha256(data).hexdigest()

def locations(source):
    m=re.search(r"(?im)^[ \t]*function\(\s*zephyr_linker_sources\b[^)]*\)"
                r"(.*?)^[ \t]*endfunction\s*\(",source,re.S)
    require(m is not None,"Cannot inspect target zephyr_linker_sources API")
    values=set(re.findall(r'"\$\{location\}"\s+STREQUAL\s+"([A-Z_]+)"',m[1]))
    require({"SECTIONS","DATA_SECTIONS","RAM_SECTIONS"}<=values,
            "Unexpected target linker location API")
    return values

def rom_only(source):
    # Accept only standalone iterable ROM definitions and their standard
    # includes, comments and whitespace.
    # No arbitrary output sections, RAM groups, assignments or custom macros.
    code=re.sub(r"/\*.*?\*/|//[^\n]*","",source,flags=re.S)
    code=re.sub(r"(?m)^[ \t]*#[ \t]*include[ \t]+[<\"]zephyr/linker/"
                r"(?:iterable_sections|linker-defs|linker-tool)\.h[>\"][ \t]*$","",code)
    # Deliberately reject conditionals/includes with unreviewed bodies.
    entries=re.findall(r"\bITERABLE_SECTION_ROM\s*\(\s*[A-Za-z_]\w*\s*,"
                       r"\s*(?:[0-9]+|Z_LINK_ITERABLE_SUBALIGN)\s*\)",code)
    remainder=re.sub(r"\bITERABLE_SECTION_ROM\s*\(\s*[A-Za-z_]\w*\s*,"
                     r"\s*(?:[0-9]+|Z_LINK_ITERABLE_SUBALIGN)\s*\)\s*;?","",code)
    return bool(entries) and not remainder.strip()

CALL=re.compile(r"(?im)^([ \t]*zephyr_linker_sources\s*\(\s*)"
                r"([A-Z_]+)\b([^)]*)(\))")

def plan(base,modules,audit):
    ext=base/"zephyr/cmake/modules/extensions.cmake"
    supported=locations(ext.read_text(encoding="utf-8"))
    report={"target_locations":sorted(supported),"target_api_sha256":digest(ext.read_bytes()),
            "calls":[]}
    edits={}
    diff=[]
    output=audit/"v18-linker-compat.json"
    def save():
        output.write_text(json.dumps(report,indent=2)+"\n")
        (audit/"v18-linker-compat.patch").write_text("".join(diff))
    save()
    for name in modules:
        module=base/"modules"/name
        # Only actual production CMake files in the six new modules.
        for path in sorted(module.rglob("CMakeLists.txt")):
            if any(part in (".git","test","tests","samples","docs","fixtures")
                   for part in path.relative_to(module).parts):
                continue
            original=path.read_text(encoding="utf-8")
            def replace(m):
                location=m[2]
                # Valid existing calls are untouched, including all RAM
                # data-section registrations.
                row={"path":path.relative_to(base).as_posix(),"location":location,
                     "call":m[0],"status":"inspecting"}
                report["calls"].append(row)
                save()
                if location in supported:
                    row["status"]="already_supported"
                    return m[0]
                require(location=="ROM_SECTIONS",
                        "Unsupported linker location "+location+" in "+str(path))
                # Parse literal file arguments, optionally SORT_KEY. Reject
                # generator expressions/variables and any unreviewed syntax.
                args=re.sub(r"(?m)#[^\n]*","",m[3]).split()
                if "SORT_KEY" in args:
                    i=args.index("SORT_KEY")
                    require(i+1<len(args) and re.fullmatch(r"[A-Za-z0-9_]+",args[i+1]),
                            "Unexpected linker sort key in "+str(path))
                    del args[i:i+2]
                require(bool(args),"No ROM linker snippet in "+str(path))
                row["snippets"]=[]
                for arg in args:
                    arg=arg.strip('"')
                    require(re.fullmatch(r"[A-Za-z0-9_./+-]+\.ld",arg) is not None,
                            "Unreviewed linker snippet path: "+arg)
                    snippet=(path.parent/arg).resolve()
                    require(snippet.is_relative_to(module.resolve()) and snippet.is_file(),
                            "Missing/outside linker snippet: "+arg)
                    body=snippet.read_bytes()
                    ok=rom_only(body.decode("utf-8"))
                    row["snippets"].append({"path":snippet.relative_to(module.resolve()).as_posix(),
                                            "sha256":digest(body),"rom_only":ok})
                    save()
                    require(ok,"ROM_SECTIONS body needs review: "+str(snippet))
                row["status"]="ported_to_SECTIONS"
                print("Zephyr 3.5 ROM iterable compatibility:",path.relative_to(base))
                return m[1]+"SECTIONS"+m[3]+m[4]
            updated=CALL.sub(replace,original)
            if updated!=original:
                edits[path]=updated.encode("utf-8")
                rel=path.relative_to(base).as_posix()
                diff.extend(difflib.unified_diff(original.splitlines(keepends=True),
                    updated.splitlines(keepends=True),fromfile="a/"+rel,tofile="b/"+rel))
            save()
    # Preparation must discover the actual Custom Settings registration,
    # not silently claim to have fixed a source tree it did not inspect.
    require(any(r["path"].startswith("modules/zmk-feature-custom-settings/")
                for r in report["calls"]),"No Custom Settings linker call found")
    save()
    return edits
