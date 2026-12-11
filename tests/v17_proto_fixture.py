"""Test-only structural model of the two bounded nanopb schemas.

This does not encode/decode protobuf. The production build generates real
nanopb C files from the exact client schemas.
"""
import re
def make_header(proto,options):
    text=re.sub(r"//[^\n]*|/\*.*?\*/","",proto,flags=re.S)
    prefix=re.search(r"\bpackage\s+([\w.]+);",text).group(1).replace(".","_")+"_"
    opts={}
    for line in options.splitlines():
        m=re.fullmatch(r"([\w.]+)\s+(max_count|max_size):(\d+)",line.strip())
        if m: opts[(m[1].split(".")[-2],m[1].split(".")[-1],m[2])]=int(m[3])
    blocks=[]
    for m in re.finditer(r"\b(message|enum)\s+(\w+)\s*\{",text):
        depth=1; end=m.end()
        while depth:
            depth+=(text[end]=="{")-(text[end]=="}");end+=1
        blocks.append((m[1],m[2],text[m.end():end-1]))
    messages={name for kind,name,_ in blocks if kind=="message"}
    enums={name for kind,name,_ in blocks if kind=="enum"}
    out=["#pragma once","#include <stdint.h>","#include <stdbool.h>","#include <stddef.h>"]
    fields_re=r"(?:(repeated)\s+)?(\w+)\s+(\w+)\s*=\s*(\d+)\s*;"
    scalar={"bool":"bool","uint32":"uint32_t","int32":"int32_t","sint32":"int32_t"}
    for kind,name,body in blocks:
        if kind=="enum":
            vals=re.findall(r"(\w+)\s*=\s*(\d+)\s*;",body)
            out.append("typedef enum {"+",".join(prefix+name+"_"+k+"="+v for k,v in vals)+"} "+prefix+name+";")
    pending=[(name,body) for kind,name,body in blocks if kind=="message"]
    emitted=set()
    def field(name,rep,typ,key,oneof=False):
        ctyp=scalar.get(typ,prefix+typ)
        if typ=="string":
            assert not rep
            return ["char "+key+"["+str(opts[name,key,"max_size"])+"];"]
        if rep:
            return ["size_t "+key+"_count;",ctyp+" "+key+"["+str(opts[name,key,"max_count"])+"];"]
        return (["bool has_"+key+";"] if typ in messages and not oneof else [])+[ctyp+" "+key+";"]
    while pending:
        done=[]
        for name,body in pending:
            dependencies={typ for _,typ,_,_ in re.findall(fields_re,body) if typ in messages}
            if not dependencies<=emitted:continue
            rows=[]
            for one in re.finditer(r"\boneof\s+(\w+)\s*\{([^{}]*)\}",body,re.S):
                rows.append("unsigned which_"+one[1]+";")
                rows.append("union {")
                for rep,typ,key,number in re.findall(fields_re,one[2]):
                    rows+=field(name,rep,typ,key,True)
                    out.append("#define "+prefix+name+"_"+key+"_tag "+number)
                rows.append("} "+one[1]+";")
            rest=re.sub(r"\boneof\s+\w+\s*\{[^{}]*\}","",body,flags=re.S)
            for rep,typ,key,_ in re.findall(fields_re,rest):rows+=field(name,rep,typ,key)
            if not rows:rows=["char unused;"]
            out.append("typedef struct {\n"+"\n".join(rows)+"\n} "+prefix+name+";")
            out.append("#define "+prefix+name+"_init_zero {0}")
            out.append("#define "+prefix+name+"_fields NULL")
            done.append((name,body));emitted.add(name)
        assert done,"Unresolved schema dependencies"
        pending=[item for item in pending if item not in done]
    return "\n".join(out)+"\n"
