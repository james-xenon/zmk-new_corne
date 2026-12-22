#!/usr/bin/env python3
"""V21 additive interfaces. Run after V20 installers, on isolated west checkout.
No source modification until all anchor checks and source inventory succeed.
"""
import argparse, difflib, hashlib, json, re, struct, subprocess, zlib
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/'dya/v21'

def require(ok,msg):
    if not ok: raise RuntimeError(msg)
def once(s,old,new):
    require(s.count(old)==1,'V21 unexpected anchor: '+old[:100]); return s.replace(old,new,1)
def digest(data): return hashlib.sha256(data).hexdigest()
def stock_hold(s):
    require('corne_ht_snapshot' not in s,'V21 hold-tap already installed')
    # V23: the existing RPC supports only positions 0..63. Use a byte for
    # each position instead of four; immutable snapshots and NVS format stay.
    s=once(s,'#include <zephyr/device.h>','#include <zephyr/device.h>\n#include <zephyr/sys/util.h>\n#include <stdint.h>')
    s=once(s,'int32_t hold_trigger_key_positions[];', 'uint8_t hold_trigger_key_positions[64];')
    bounds = """
#define CORNE_HT_CHECK_POS(node, prop, idx) \\
    BUILD_ASSERT(DT_PROP_BY_IDX(node, prop, idx) < 64u, "Corne Hold-Tap position must be 0..63");
#define CORNE_HT_CHECK_INST(n) \\
    BUILD_ASSERT(DT_INST_PROP_LEN(n, hold_trigger_key_positions) <= 64u, "Corne Hold-Tap position count exceeds 64"); \\
    DT_INST_FOREACH_PROP_ELEM(n, hold_trigger_key_positions, CORNE_HT_CHECK_POS)
DT_INST_FOREACH_STATUS_OKAY(CORNE_HT_CHECK_INST)
#undef CORNE_HT_CHECK_INST
#undef CORNE_HT_CHECK_POS
"""
    s=once(s,'#define KP_INST(n)',bounds+'#define KP_INST(n)')
    s=once(s,'const struct behavior_hold_tap_config *config;','const struct behavior_hold_tap_config *config;\n    struct behavior_hold_tap_config corne_snapshot;')
    s=once(s,'static struct active_hold_tap *store_hold_tap(','''static const struct behavior_hold_tap_config *corne_ht_snapshot(
    struct active_hold_tap *slot,const struct behavior_hold_tap_config *stock);
static struct active_hold_tap *store_hold_tap(''')
    s=once(s,'active_hold_taps[i].config = config;', 'active_hold_taps[i].config = corne_ht_snapshot(&active_hold_taps[i],config);')
    s=once(s,'    LOG_DBG("%d new undecided hold_tap", event.position);','    cfg = hold_tap->config;\n    LOG_DBG("%d new undecided hold_tap", event.position);')
    return once(s,'DT_INST_FOREACH_STATUS_OKAY(KP_INST)','DT_INST_FOREACH_STATUS_OKAY(KP_INST)\n#include "corne_v21_hold_tap.inc"')

def rgb_behavior(s):
    s=once(s,'#include <zmk/rgb_underglow.h>','#include <zmk/rgb_underglow.h>\n#include "../corne_v21.h"')
    anchor='static int on_keymap_binding_pressed(struct zmk_behavior_binding *binding,\n                                     struct zmk_behavior_binding_event event) {'
    s=once(s,'static const struct behavior_parameter_value_metadata no_arg_values[] = {','static const struct behavior_parameter_value_metadata no_arg_values[] = {\n    {.display_name = "Smoothing +100 ms", .type = BEHAVIOR_PARAMETER_VALUE_TYPE_VALUE, .value = 0x43534601u},\n    {.display_name = "Smoothing -100 ms", .type = BEHAVIOR_PARAMETER_VALUE_TYPE_VALUE, .value = 0x43534602u},\n    {.display_name = "Rise +100 ms", .type = BEHAVIOR_PARAMETER_VALUE_TYPE_VALUE, .value = 0x43534603u},\n    {.display_name = "Rise -100 ms", .type = BEHAVIOR_PARAMETER_VALUE_TYPE_VALUE, .value = 0x43534604u},\n    {.display_name = "Fall +100 ms", .type = BEHAVIOR_PARAMETER_VALUE_TYPE_VALUE, .value = 0x43534605u},\n    {.display_name = "Fall -100 ms", .type = BEHAVIOR_PARAMETER_VALUE_TYPE_VALUE, .value = 0x43534606u},\n    {.display_name = "Restore effect smoothing", .type = BEHAVIOR_PARAMETER_VALUE_TYPE_VALUE, .value = 0x43534607u},')
    return once(s,anchor,anchor+'''
    if(binding->param1>=0x43534601u&&binding->param1<=0x43534607u){
        extern int corne_rgb_adjust_smoothing(unsigned command);
        return corne_rgb_adjust_smoothing(binding->param1);
    }
#if !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    if (binding->param1 == CORNE_V21_POLICY_TAG) {
        extern bool corne_activity_remote_allowed(void);
        if(!corne_activity_remote_allowed())return -EBUSY;
        return corne_widget_policy_remote(binding->param2);
    }
    if (binding->param1 == CORNE_V21_RADIO_TAG) {
        extern bool corne_activity_remote_allowed(void);
        if(!corne_activity_remote_allowed())return -EBUSY;
        return corne_radio_remote((int32_t)binding->param2);
    }
    if (binding->param1 == CORNE_V21_RAW_TAG) {
        extern bool corne_activity_remote_allowed(void);
        if (binding->param2>2) return -EINVAL;
        if (binding->param2==1&&!corne_activity_remote_allowed())return -EBUSY;
        corne_raw_capture(binding->param2);return 0;
    }
    if ((binding->param1 & 0xffffff00u) == CORNE_V21_STYLE_TAG) {
        extern bool corne_activity_remote_allowed(void);
        if (!corne_activity_remote_allowed()) return -EBUSY;
        return corne_style_remote(binding->param1 & 255u,(int32_t)binding->param2);
    }
    if (binding->param1 == CORNE_V21_MONITOR_TAG) {
        extern bool corne_activity_remote_allowed(void);
        /* Stop is safe even during manual sleep. Never record activity. */
        if (binding->param2 && !corne_activity_remote_allowed()) return -EBUSY;
        return corne_v21_watchdog_configure(binding->param2);
    }
    if ((binding->param1 & CORNE_V21_RGB_MASK) == CORNE_V21_RGB_TAG) {
        extern bool corne_activity_remote_allowed(void);
        if (!corne_activity_remote_allowed()) return -EBUSY;
        int32_t v[CORNE_V21_RGB_VALUES];
        corne_rgb_unpack(binding->param1,binding->param2,v);
        return corne_rgb_remote(v);
    }
#endif
''')

def battery_hook(s):
    anchor='static struct peripheral_slot peripherals[ZMK_SPLIT_BLE_PERIPHERAL_COUNT];'
    s=once(s,anchor,anchor+'\n#include "corne_v21_right_battery.inc"')
    anchor='    slot->state = PERIPHERAL_SLOT_STATE_OPEN;'
    s=once(s,anchor,'    corne_bat_clear((unsigned)index);\n'+anchor)
    anchor='    uint8_t battery_level = ((uint8_t *)data)[0];'
    require(s.count(anchor)==2,'V21 expected two BAS receive paths')
    return s.replace(anchor,anchor+'\n    corne_bat_sample(peripheral_slot_index_for_conn(conn),battery_level);')

def runtime_keymap(data):
    rows=["", "/* Corne V22 preallocated independent Hold-Tap slots. */", "/ {", "    behaviors {"]
    for i in range(32):
        rows.append(f'        corneht{i}: corneht{i} {{ compatible = "zmk,behavior-hold-tap"; #binding-cells = <2>; tapping-term-ms = <200>; flavor = "tap-preferred"; bindings = <&none>, <&none>; }};')
    rows.extend(["    };", "};", ""])
    require(b"corneht0:" not in data,"V22 runtime slots already installed")
    return data+b"\n".join(x.encode() for x in rows)

def source_parts(documents):
    """Split related files into shared, independently encoded DEFLATE spans.
    Each logical file is still a complete RFC1950 zlib stream. FULL_FLUSH
    aligns spans to bytes and resets the history; the final block and Adler32
    belong to the individual document. The keyboard never decompresses.
    """
    rows=[(zlib.compress(data,9),) for data in documents]
    def span(data):
        c=zlib.compressobj(9,wbits=-15)
        return c.compress(data)+c.flush(zlib.Z_FULL_FLUSH)
    def wrap(parts,data):
        return (b'\x78\xda',*parts,b'\x03\x00'+struct.pack('>I',zlib.adler32(data)))
    def cost(pair):
        # Include 32-bit pointer/length descriptor overhead in selection.
        return sum(map(len,{p for row in pair for p in row}))+8*sum(map(len,pair))
    for i,j in ((0,5),(1,6)):
        a,b=documents[i],documents[j]
        if a==b:
            rows[j]=rows[i]
            continue
        aa=a.splitlines(keepends=True)
        bb=b.splitlines(keepends=True)
        # Keymap generation inserts includes near the beginning and adds slots
        # at the end. Share the long middle, not just the common prefix.
        first,second=[],[]
        for tag,ai,aj,bi,bj in difflib.SequenceMatcher(None,aa,bb,autojunk=False).get_opcodes():
            if tag=='equal':
                packed=span(b''.join(aa[ai:aj]))
                first.append(packed);second.append(packed)
            else:
                if ai!=aj: first.append(span(b''.join(aa[ai:aj])))
                if bi!=bj: second.append(span(b''.join(bb[bi:bj])))
        candidate=(wrap(first,a),wrap(second,b))
        if cost(candidate)<cost((rows[i],rows[j])):
            rows[i],rows[j]=candidate
    for data,parts in zip(documents,rows):
        require(zlib.decompress(b''.join(parts))==data,"V23 source stream roundtrip failed")
    return rows

def source_table(base,effective_keymap=None):
    paths=[('keymap',ROOT/'config/eyelash_corne.keymap'),
           ('config',ROOT/'config/eyelash_corne.conf'),
           ('left.conf',ROOT/'boards/shields/eyelash_corne/eyelash_corne_left.conf'),
           ('right.conf',ROOT/'boards/shields/eyelash_corne/eyelash_corne_right.conf'),
           ('studio.conf',ROOT/'dya/studio.conf'),
           ('effective.keymap',base/'config/eyelash_corne.keymap'),
           ('effective.conf',base/'config/eyelash_corne.conf')]
    c=['/* V23: independent zlib streams with shared immutable Flash segments. */',
       'struct corne_source_part { const uint8_t *data; size_t size; };',
       'struct corne_v21_source { const char *name; const struct corne_source_part *parts; size_t count; size_t size; };']
    documents=[(effective_keymap if name=='effective.keymap' and effective_keymap is not None else p.read_bytes()).replace(b'\r\n',b'\n') for name,p in paths]
    hashes={name:digest(data) for (name,_),data in zip(paths,documents)}
    parts=source_parts(documents)
    pool={}
    for part in dict.fromkeys(p for row in parts for p in row):
        symbol=f'source_part_{len(pool)}'
        pool[part]=symbol
        c.append(f'static const uint8_t {symbol}[] = {{')
        for j in range(0,len(part),24):
            c.append('    '+','.join(str(x) for x in part[j:j+24])+',')
        c.append('};')
    entries=[]
    descriptors={}
    for (name,_),row in zip(paths,parts):
        if row not in descriptors:
            symbol=f'source_desc_{len(descriptors)}'
            descriptors[row]=symbol
            c.append(f'static const struct corne_source_part {symbol}[] = {{')
            c.extend(f'    {{{pool[p]},sizeof({pool[p]})}},' for p in row)
            c.append('};')
        symbol=descriptors[row]
        entries.append(f'    {{"{name}",{symbol},{len(row)}u,{sum(map(len,row))}u}},')
    c.extend(['static const struct corne_v21_source corne_v21_sources[] = {',*entries,'};'])
    c.append("""static size_t corne_v21_source_read(const struct corne_v21_source *s,
                                     size_t offset, uint8_t *dst, size_t cap) {
    if (offset>=s->size || !cap) return 0;
    size_t written=0;
    for (size_t i=0;i<s->count && written<cap;i++) {
        const struct corne_source_part *p=&s->parts[i];
        if (offset>=p->size) {offset-=p->size;continue;}
        size_t n=p->size-offset;
        if (n>cap-written) n=cap-written;
        memcpy(dst+written,p->data+offset,n);
        written+=n;offset=0;
    }
    return written;
}""")
    return '\n'.join(c)+'\n',hashes,sum(map(len,documents)),sum(map(len,pool))

def plan(base,role):
    zmk=base/'zmk'; app=zmk/'app'; src=app/'src'; edits={}
    def put(path,data): edits[path]=data.encode() if isinstance(data,str) else data
    def read(path): return path.read_text()
    def copy(name,path): put(path,(SRC/name).read_bytes())
    def add_new(name,path):
        require(not path.exists(),'Unexpected V21 file: '+str(path)); copy(name,path)
    # Keep original checked-in V20 power sources byte-for-byte. The installed
    # rgb file gets one include, validated by --verify after the ARM build.
    rgb=src/'rgb_underglow.c'
    original=(ROOT/'patches/rgb_underglow.c').read_bytes()
    require(rgb.read_bytes()==original,'V21 expected V20 RGB source')
    put(rgb,original+b'\n#include "corne_v21_rgb.inc"\n')
    add_new('rgb_api.inc',src/'corne_v21_rgb.inc')
    put(src/'corne_columns.h',(ROOT/'dya/v34/columns.h').read_bytes())
    add_new('corne_v21.h',src/'corne_v21.h')
    add_new('watchdog.c',src/'corne_v21_watchdog.c')
    add_new('radio.c',src/'corne_v21_radio.c')
    add_new('monitor_policy.h',src/'corne_v21_monitor_policy.h')
    p=src/'behaviors/behavior_rgb_underglow.c'; put(p,rgb_behavior(read(p)))
    cmake=app/'CMakeLists.txt'; cm=read(cmake)
    # This source is added on ordinary left/right builds only; settings-reset
    # matrix never calls this installer.
    cm+='\ntarget_sources(app PRIVATE src/corne_v21_watchdog.c src/corne_v21_radio.c)\n'
    if role=='left':
        p=src/'behaviors/behavior_hold_tap.c'
        hold=stock_hold(read(p))
        # The metadata must match the active child actions rather than the
        # empty-slot defaults. The temporary copy never survives this call.
        hold=once(hold,'#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)\nstatic int hold_tap_parameter_metadata', '''static const struct behavior_hold_tap_config *runtime_config(const struct behavior_hold_tap_config *,struct behavior_hold_tap_config *);
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
static int hold_tap_parameter_metadata''')
        hold=once(hold,'const struct behavior_hold_tap_config *cfg = hold_tap->config;', 'struct behavior_hold_tap_config runtime_metadata_copy;\n    const struct behavior_hold_tap_config *cfg = runtime_config(hold_tap->config,&runtime_metadata_copy);')
        hold=once(hold,'    struct behavior_hold_tap_data *data = hold_tap->data;', '    struct behavior_hold_tap_data *data = hold_tap->data;\n    data->set=(struct behavior_parameter_metadata_set){0};')
        hold=once(hold,'#include "corne_v21_hold_tap.inc"','#define CORNE_RUNTIME_HT_ENABLED 1\n#include "corne_v21_hold_tap.inc"')
        put(p,hold)
        add_new('v22/runtime_ht.inc',src/'behaviors/corne_runtime_ht.inc')
        add_new('v22/corne_v22.h',src/'behaviors/corne_v22.h')
        add_new('hold_tap_runtime.inc',src/'behaviors/corne_v21_hold_tap.inc')
        add_new('corne_v21.h',src/'behaviors/corne_v21.h')
        km=base/'config/eyelash_corne.keymap'
        effective=runtime_keymap(km.read_bytes())
        put(km,effective)
        snapshot,hashes,raw_size,compressed_size=source_table(base,effective)
        # Include the actual dependency revision, effective keymap and
        # configuration identity. Unknown firmware never loads old overrides.
        rev=subprocess.check_output(['git','-c','safe.directory='+str(zmk.resolve()),'-C',str(zmk),'rev-parse','HEAD'],text=True).strip()
        require(re.fullmatch(r'[0-9a-f]{40}',rev),'Unexpected ZMK revision')
        geometry={str(p.relative_to(ROOT)):digest(p.read_bytes()) for p in
                  sorted((ROOT/'boards/shields/eyelash_corne').glob('*')) if p.is_file()}
        identity=digest(json.dumps([rev,hashes,geometry],sort_keys=True).encode())[:16]
        put(src/'behaviors/corne_v21_identity.h',f'#define CORNE_HT_IDENTITY "{identity}"\n')
        p=src/'split/bluetooth/central.c'; put(p,battery_hook(read(p)))
        add_new('right_battery.inc',src/'split/bluetooth/corne_v21_right_battery.inc')
        p=src/'studio/corne_encoder_rpc.c'
        put(p,read(p)+'''\nint corne_v21_encoder_reset_all(void) {
    for (unsigned l=0;l<ZMK_KEYMAP_LAYERS_LEN;l++) {
        for (unsigned d=0;d<2;d++) {
            int rc=save_record(l,d,(struct corne_encoder_record){0});
            if (rc) return rc;
        }
    }
    return 0;
}\n''')
        p=src/'keymap.c'; s=read(p)
        s=once(s,'#include <zmk/keymap.h>','#include <zmk/keymap.h>\n#include "corne_v21.h"')
        anchor='int zmk_keymap_position_state_changed(uint8_t source, uint32_t position, bool pressed,\n                                      int64_t timestamp) {'
        s=once(s,anchor,anchor+'\n    corne_v21_diag_event(position,pressed);')
        put(p,s)
        add_new('diagnostics.c',src/'corne_v21_diagnostics.c')
        add_new('corne_v21_rpc.c',src/'studio/corne_v21_rpc.c')
        put(src/'studio/corne_v21_sources.inc',snapshot)
        for ext in ('proto','options'):
            add_new('corne_v21.'+ext,base/'modules/msgs/zmk-studio-messages/proto/corne/v21'/('corne_v21.'+ext))
        anchor='                        ${ZEPHYR_ZMK_STUDIO_MESSAGES_MODULE_DIR}/proto/zmk/custom.proto\n'
        cm=once(cm,anchor,anchor+'                        ${ZEPHYR_ZMK_STUDIO_MESSAGES_MODULE_DIR}/proto/corne/v21/corne_v21.proto\n')
        cm+='target_sources(app PRIVATE src/studio/corne_v21_rpc.c src/corne_v21_diagnostics.c)\n'
        info={'source_hashes':hashes,'source_bytes':raw_size,'compressed_bytes':compressed_size,'holdtap_identity':identity,'zmk_revision':rev}
    else:
        info={}
    from install_v21_extended import extend_plan
    cm=extend_plan(base,role,edits,cm)
    from install_v21_final import extend_final_plan
    cm=extend_final_plan(base,role,edits,cm)
    from install_v22 import extend_v22_plan
    cm=extend_v22_plan(base,role,edits,cm)
    from install_direct_display import extend_direct_plan
    cm=extend_direct_plan(base,role,edits,cm)
    from port_v27_messages import extend_message_plan
    extend_message_plan(base,role,edits)
    from install_v28_2 import extend_layer_flash_plan
    extend_layer_flash_plan(base,role,edits)
    from install_v29_tapdance import extend_tapdance_plan
    extend_tapdance_plan(base,role,edits)
    from install_v30_events import extend_event_plan
    extend_event_plan(base,role,edits)
    from install_v35_trace import extend_trace_plan
    extend_trace_plan(base,role,edits)
    from install_v39_typing import extend_typing_plan
    extend_typing_plan(base,role,edits)
    put(cmake,cm)
    return edits,info

def install(base,audit,role):
    edits,info=plan(base,role)
    audit.mkdir(parents=True,exist_ok=True)
    report={'role':role,'info':info,'changes':{str(p.relative_to(base)):{'before':digest(p.read_bytes()) if p.exists() else None,'after':digest(data)} for p,data in edits.items()}}
    for p,data in edits.items():
        p.parent.mkdir(parents=True,exist_ok=True); p.write_bytes(data)
    (audit/'v21-source-changes.json').write_text(json.dumps(report,indent=2)+'\n')
    verify(base,audit,role)

def verify(base,audit,role):
    data=json.loads((audit/'v21-source-changes.json').read_text())
    require(data['role']==role,'V21 role mismatch')
    for p,row in data['changes'].items():
        path=base/p
        require(path.is_file() and digest(path.read_bytes())==row['after'],'V21 source mismatch: '+p)
    rgb=base/'zmk/app/src/rgb_underglow.c'
    require(rgb.read_bytes()==(ROOT/'patches/rgb_underglow.c').read_bytes()+b'\n#include "corne_v21_rgb.inc"\n','V21 modified V20 RGB engine')
    print('V21 installed source verification passed',role)

if __name__=='__main__':
    parser=argparse.ArgumentParser(); parser.add_argument('--base',type=Path,required=True); parser.add_argument('--audit',type=Path,required=True)
    parser.add_argument('--role',choices=['left','right'],required=True); parser.add_argument('--verify',action='store_true')
    args=parser.parse_args(); (verify if args.verify else install)(args.base,args.audit,args.role)
