#!/usr/bin/env python3
'''Install a direct nice!view UI on the isolated, pinned west checkout.
Do not alter the Sharp driver, SPI, pinctrl, LVGL sources or settings.
'''
from pathlib import Path
import re
ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/"dya/v23_direct"

def once(s,a,b):
    if s.count(a)!=1:raise RuntimeError("Direct display unexpected anchor: "+a[:120])
    return s.replace(a,b,1)

def app_kconfig(s):
    s=once(s,"menuconfig ZMK_DISPLAY\n",'''config CORNE_DIRECT_DISPLAY
    bool "Corne direct nice!view status renderer"
    default y if SHIELD_NICE_VIEW
    select ZMK_WPM if ZMK_SPLIT_ROLE_CENTRAL

menuconfig ZMK_DISPLAY
''')
    s=once(s,"    select LVGL\n","    select LVGL if !CORNE_DIRECT_DISPLAY\n")
    s=once(s,"    imply LV_CONF_MINIMAL\n","    imply LV_CONF_MINIMAL if !CORNE_DIRECT_DISPLAY\n")
    return once(s,"if ZMK_DISPLAY\n","if ZMK_DISPLAY && !CORNE_DIRECT_DISPLAY\n")

def shield_kconfig(s):
    s=once(s,"if SHIELD_NICE_VIEW\n","if SHIELD_NICE_VIEW && !CORNE_DIRECT_DISPLAY\n")
    return s+'''
# The direct renderer still supports the original foreground polarity.
if SHIELD_NICE_VIEW && CORNE_DIRECT_DISPLAY
config NICE_VIEW_WIDGET_INVERTED
    bool "Invert custom status widget colors"
endif
'''

def app_cmake(s):
    if s.count("target_sources_ifdef(CONFIG_ZMK_DISPLAY app PRIVATE main.c)")!=1:
        raise RuntimeError("Unexpected pinned display CMake")
    return '''if(CONFIG_CORNE_DIRECT_DISPLAY AND CONFIG_ZMK_DISPLAY)
  target_sources(app PRIVATE corne_direct.c corne_direct_render.c)
else()
'''+s+"\nendif()\n"

def app_main(s):
    s=once(s,"#include <lvgl.h>","#if IS_ENABLED(CONFIG_LVGL)\n#include <lvgl.h>\n#endif")
    return once(s,"#if IS_ENABLED(CONFIG_ARCH_POSIX)",
                "#if IS_ENABLED(CONFIG_ARCH_POSIX) && IS_ENABLED(CONFIG_LVGL)")

def extract_art(s):
    '''Keep the original right-hand pictures byte-for-byte, without LVGL.
    The pinned art.c has 8 palette bytes followed by 68*18 packed bytes.
    '''
    out=["/* Derived at build time from ZMK nice_view/widgets/art.c.",
         " * Copyright (c) 2023 Collin Hodge and The ZMK Contributors.",
         " * SPDX-License-Identifier: MIT */",
         "#include <stdint.h>"]
    for name in ("balloon","mountain"):
        array=re.search(r"\b"+name+r"_map\[\]\s*=\s*\{(.*?)\};",s,re.S)
        desc=re.search(r"\b"+name+r"\s*=\s*\{(.*?)\};",s,re.S)
        if not array or not desc:raise RuntimeError("Original nice_view art missing")
        d=desc.group(1)
        if not all(re.search(pattern,d) for pattern in (
                r"\.header\.cf\s*=\s*LV_IMG_CF_INDEXED_1BIT",
                r"\.header\.w\s*=\s*140\b",r"\.header\.h\s*=\s*68\b",
                r"\.data_size\s*=\s*1232\b",r"\.data\s*=\s*"+name+r"_map\b")):
            raise RuntimeError("Unexpected original art dimensions")
        a=array.group(1)
        if a.count("#endif")!=1 or "#else" not in a:
            raise RuntimeError("Unexpected original art palette")
        before,raw=a.split("#endif")
        normal=before.split("#else")[1]
        strip=lambda x:re.sub(r"/\*.*?\*/|//[^\n]*","",x,flags=re.S)
        if [int(x,16) for x in re.findall(r"0x[0-9a-fA-F]+",strip(normal))]!=[0,0,0,255,255,255,255,255]:
            raise RuntimeError("Unexpected original art colors")
        raw=strip(raw)
        if re.sub(r"0x[0-9a-fA-F]+|[\s,]","",raw):
            raise RuntimeError("Unexpected art initializer")
        data=bytes(int(x,16) for x in re.findall(r"0x[0-9a-fA-F]+",raw))
        if len(data)!=1224:raise RuntimeError("Unexpected original art bytes")
        out.append("static const uint8_t corne_art_"+name+"[1224] = {")
        out.extend("    "+",".join("0x%02x"%v for v in data[i:i+24])+"," for i in range(0,len(data),24))
        out.append("};")
    return "\n".join(out)+"\n"

def extend_direct_plan(base,role,edits,cm):
    if role not in ("left","right"):raise RuntimeError("Not a normal Corne target")
    app=base/"zmk/app"
    disp=app/"src/display"; shield=app/"boards/shields/nice_view"
    def read(p):return edits[p].decode() if p in edits else p.read_text()
    def put(p,s):edits[p]=s.encode() if isinstance(s,str) else s
    for p,func in ((disp/"Kconfig",app_kconfig),
                   (shield/"Kconfig.defconfig",shield_kconfig),
                   (disp/"CMakeLists.txt",app_cmake),(app/"src/main.c",app_main)):
        put(p,func(read(p)))
    files={"direct.c":"corne_direct.c","render.c":"corne_direct_render.c",
           "render.h":"corne_direct_render.h","glyphs.inc":"glyphs.inc"}
    for n,target in files.items():
        p=disp/target
        if p.exists() or p in edits:raise RuntimeError("Unexpected existing direct UI source")
        text=(SRC/n).read_text()
        if n=="render.c":text=once(text,'#include "render.h"','#include "corne_direct_render.h"')
        put(p,text)
    if role=="right":
        p=disp/"corne_direct_art.inc"
        if p.exists() or p in edits:raise RuntimeError("Unexpected existing direct art")
        put(p,extract_art((shield/"widgets/art.c").read_text()))
    return cm
