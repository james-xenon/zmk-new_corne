"""V30: visual notification hooks, applied only to pinned audited runtime sources."""
from pathlib import Path
import json,hashlib
ROOT=Path(__file__).resolve().parents[1]
def extend_event_plan(base,role,edits):
    if role!='left':return
    for item in json.loads((ROOT/'dya/v30/runtime_events.json').read_text()):
        p=base/'modules'/item['module']/item['file']
        text=(edits[p] if p in edits else p.read_bytes()).decode().replace("\r\n","\n")
        if hashlib.sha256(text.encode()).hexdigest()!=item['sha256']:raise RuntimeError('V30 unexpected event source: '+str(p))
        for a,b in item['changes']:
            if text.count(a)!=1:raise RuntimeError('V30 unexpected event anchor')
            text=text.replace(a,b,1)
        edits[p]=('#include <stdint.h>\nextern void corne_event_flash(unsigned kind,uint32_t id);\n'+text).encode()
    p=base/'modules/zmk-feature-runtime-tapdance/src/runtime_tapdance/runtime_tapdance.c'
    text=edits[p].decode()
    a='    seq->action_pressed = true;'
    if text.count(a)!=1:raise RuntimeError('V30 unexpected Tap Dance finish anchor')
    text=text.replace(a,'    corne_event_flash(5u+seq->taps,seq->slot);\n'+a,1)
    edits[p]=('#include <stdint.h>\nextern void corne_event_flash(unsigned kind,uint32_t id);\n'+text).encode()
