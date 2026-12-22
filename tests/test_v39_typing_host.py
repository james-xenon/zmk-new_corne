#!/usr/bin/env python3
"""V39.1 regression: run audited combo state machines with host event/timer adapters.
No replacement combo algorithm. This is not Zephyr or a physical keyboard test.
"""
from pathlib import Path
import hashlib, json, subprocess, tempfile, sys
ROOT=Path(__file__).resolve().parents[1]
FIX=ROOT/'tests/fixtures/v39'
sys.path.insert(0,str(ROOT/'scripts'))
from install_v39_typing import extend_typing_plan
from install_v39_1_combo import patch_runtime,extend_combo_plan,OLD,NEW

# A fresh west checkout must not receive either V39 recognition modification.
installer=(ROOT/'scripts/install_v21.py').read_text()
assert 'install_v39_typing' not in installer and 'extend_typing_plan' not in installer
for role in ('left','right'):
    edits={Path('combo.c'):b'static',Path('runtime_combo.c'):b'runtime'}
    before=edits.copy()
    extend_typing_plan(Path('.'),role,edits)
    assert edits==before

static=(FIX/'static_combo.c').read_text()
runtime=(FIX/'runtime_combo.c').read_text()
item=next(x for x in json.loads((ROOT/'dya/v30/runtime_events.json').read_text()) if x['module']=='zmk-feature-runtime-combo')
assert hashlib.sha256(runtime.encode()).hexdigest()==item['sha256']
# Preserve the real pre-V39 runtime event flash hooks.
for a,b in item['changes']:
    assert runtime.count(a)==1
    runtime=runtime.replace(a,b,1)
# Exercise the exact installer hook after the V30 hook, not a hand-edited model.
path=Path('modules/zmk-feature-runtime-combo/src/runtime_combo/runtime_combo.c')
static_path=Path('zmk/app/src/combo.c')
plan={path:runtime.encode(),static_path:static.encode()}
extend_combo_plan(Path('.'),'right',plan)
assert plan[path]==runtime.encode() and plan[static_path]==static.encode()
extend_combo_plan(Path('.'),'left',plan)
assert plan[static_path]==static.encode()
assert plan[path].decode().replace(NEW,OLD,1)==runtime
runtime=plan[path].decode()
rows=json.loads((FIX/'combo_defaults.json').read_text())
N=len(rows)

COMMON=r'''
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <limits.h>
#include <assert.h>
#include <errno.h>
#define BIT(n) (1u<<(n))
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define MIN(a,b) ((a)<(b)?(a):(b))
#define MAX(a,b) ((a)>(b)?(a):(b))
#define LOG_DBG(...) ((void)0)
#define LOG_WRN(...) ((void)0)
#define LOG_ERR(...) ((void)0)
#define __ASSERT(c,...) assert(c)
#define ARG_UNUSED(x) (void)(x)
#define IS_ENABLED(x) 0
#define CONFIG_ZMK_COMBO_MAX_PRESSED_COMBOS 8
#define CONFIG_ZMK_RUNTIME_COMBO_MAX_POSITIONS_PER_COMBO 4
#define CONFIG_ZMK_RUNTIME_COMBO_MAX_COMBOS NCOMBOS
#define CONFIG_ZMK_RUNTIME_COMBO_DEFAULT_TIMEOUT_MS 100
#define CONFIG_ZMK_RUNTIME_COMBO_DEFAULT_REQUIRE_PRIOR_IDLE_MS 100
#define ZMK_KEYMAP_LEN 48
#define ZMK_COMBOS_LEN 20
#define ZMK_VIRTUAL_KEY_POSITION_COMBO(i) (1000+(i))
#define ZMK_EV_EVENT_BUBBLE 0
#define ZMK_EV_EVENT_CAPTURED 1
#define ZMK_EV_EVENT_HANDLED 2
#define K_MSEC(x) (x)
struct zmk_position_state_changed {int32_t position;bool state;int64_t timestamp;};
struct zmk_position_state_changed_event {struct zmk_position_state_changed data;};
typedef struct zmk_position_state_changed_event zmk_event_t;
struct zmk_listener {int unused;};
struct zmk_behavior_binding {const char *behavior_dev;uint32_t param1,param2;};
struct zmk_behavior_binding_event {uint32_t position;int64_t timestamp;};
struct k_work {int unused;};
struct k_work_delayable {struct k_work work;void (*handler)(struct k_work *);bool scheduled;int64_t deadline;};
static int64_t now;
static uint8_t layer,base_layer;
static unsigned combo_presses,combo_releases,plain_presses,plain_releases,flash_presses,flash_releases;
static unsigned last_combo_id;
static bool ordinary_down[48],behavior_down[128];
static uint8_t zmk_keymap_highest_layer_active(void){return layer;}
static int64_t k_uptime_get(void){return now;}
static void k_work_init_delayable(struct k_work_delayable*w,void(*fn)(struct k_work*)){*w=(struct k_work_delayable){.handler=fn};}
static int k_work_cancel_delayable(struct k_work_delayable*w){w->scheduled=false;return 0;}
static int k_work_schedule(struct k_work_delayable*w,int64_t delay){if(w->scheduled)return 0;w->scheduled=true;w->deadline=now+MAX(0,delay);return 1;}
static struct zmk_position_state_changed_event copy_raised_zmk_position_state_changed(const struct zmk_position_state_changed*d){return (struct zmk_position_state_changed_event){.data=*d};}
static void replay(struct zmk_position_state_changed_event e,bool reraised);
#define ZMK_EVENT_RELEASE(e) replay((e),false)
#define ZMK_EVENT_RAISE(e) replay((e),true)
static int zmk_behavior_invoke_binding(const struct zmk_behavior_binding*b,struct zmk_behavior_binding_event e,bool pressed){
    unsigned id=b->param1;assert(id<128);assert(behavior_down[id]!=pressed);behavior_down[id]=pressed;
    if(pressed){combo_presses++;last_combo_id=id;if(b->param2)layer=b->param2;}
    else{combo_releases++;if(b->param2)layer=base_layer;}
    return 0;
}
static void corne_event_flash(unsigned kind,uint32_t id){(void)id;if(kind==4)flash_presses++;if(kind==5)flash_releases++;}
'''

# Use a fixed snapshot of the user's 20 original combo definitions, not the
# mutable user's keymap file. The tests remain valid after custom keymap edits.
def mask(row):return sum(1<<l for l in row['layers'])
def init(row,i,rt):
    return '{'+(','.join([
        '.enabled=true' if rt else '.corne_name="'+row['name']+'"',
        '.key_positions={'+','.join(map(str,row['positions']))+'}',
        '.key_position_len='+str(len(row['positions'])),
        '.timeout_ms='+str(row['timeout']),'.require_prior_idle_ms='+str(row['idle']),
        '.layer_mask='+str(mask(row))+'u',
        '.behavior={"test",'+str(i)+','+str(15 if row['name']=='combo_er_nav3' else 12 if row['name']=='combo_fd_nav' else 0)+'}',
        '.slow_release_override=ZMK_RUNTIME_COMBO_SLOW_RELEASE_OFF' if rt else '.slow_release=false'
    ]))+'}'

def static_code():
    cfg=static[static.index('struct combo_cfg {'):static.index('#define PROP_BIT_AT_IDX')]
    body=static[static.index('uint8_t pressed_keys_count = 0;'):static.index('static int position_state_changed_listener')]
    init_fn=static[static.index('static int combo_init(void)'):static.index('SYS_INIT(combo_init')]
    return r'''
#define MAX_COMBO_KEYS 4
#define BYTES_FOR_COMBOS_MASK ((NCOMBOS+31)/32)
/* Model the 32-bit target's LONG_MAX in the upstream timeout code. */
#undef LONG_MAX
#define LONG_MAX INT32_MAX
typedef uintptr_t mem_addr_t;
static void sys_bitfield_set_bit(mem_addr_t p,unsigned n){((uint32_t*)p)[n/32]|=BIT(n%32);}
static void sys_bitfield_clear_bit(mem_addr_t p,unsigned n){((uint32_t*)p)[n/32]&=~BIT(n%32);}
static bool sys_bitfield_test_bit(mem_addr_t p,unsigned n){return (((uint32_t*)p)[n/32]&BIT(n%32))!=0;}
'''+cfg+'\nstatic const struct combo_cfg defaults[NCOMBOS]={'+','.join(init(r,i,False) for i,r in enumerate(rows))+'};\nstatic struct combo_cfg combos[NCOMBOS];\n'+body+init_fn+r'''
static void reset_engine(void){
    memcpy(combos,defaults,sizeof(combos));
    pressed_keys_count=active_combo_count=0;fully_pressed_combo=INT16_MAX;
    memset(candidates,0,sizeof(candidates));memset(combo_lookup,0,sizeof(combo_lookup));
    memset(active_combos,0,sizeof(active_combos));timeout_task_timeout_at=0;
    last_tapped_timestamp=last_combo_timestamp=INT32_MIN;combo_init();
}
static int handle(struct zmk_position_state_changed_event*e){return e->data.state?position_state_down(e,&e->data):position_state_up(e,&e->data);}
static unsigned pending(void){return pressed_keys_count;}
static void slow(unsigned i){combos[i].slow_release=true;}
static void set_mask(unsigned i,uint32_t mask){combos[i].layer_mask=mask;}
static void set_idle(unsigned i,unsigned idle){combos[i].require_prior_idle_ms=idle;}
'''

def runtime_code():
    state=runtime[runtime.index('struct runtime_combo_active {'):runtime.index('static void put_u16')]
    body=runtime[runtime.index('static bool combo_contains_position'):runtime.index('#if IS_ENABLED(CONFIG_ZMK_RUNTIME_COMBO_TEST)',runtime.index('static bool combo_contains_position'))]
    tapped=runtime[runtime.index('static void store_last_tapped(int64_t timestamp)'):runtime.index('static int keycode_state_changed_listener',runtime.index('static void store_last_tapped(int64_t timestamp)'))]
    return r'''
enum zmk_runtime_combo_slow_release_override {ZMK_RUNTIME_COMBO_SLOW_RELEASE_INHERIT,ZMK_RUNTIME_COMBO_SLOW_RELEASE_ON,ZMK_RUNTIME_COMBO_SLOW_RELEASE_OFF};
struct zmk_runtime_combo_config {bool enabled;uint8_t key_position_len;int32_t key_positions[4];uint32_t layer_mask;uint16_t timeout_ms,require_prior_idle_ms;enum zmk_runtime_combo_slow_release_override slow_release_override;struct zmk_behavior_binding behavior;};
struct zmk_runtime_combo_global_settings {uint16_t timeout_ms,require_prior_idle_ms;bool slow_release;};
static struct zmk_runtime_combo_global_settings runtime_combo_global_cache;
static bool runtime_combo_global_cache_valid;
'''+ '\nstatic const struct zmk_runtime_combo_config defaults[NCOMBOS]={'+','.join(init(r,i,True) for i,r in enumerate(rows))+'};\nstatic struct zmk_runtime_combo_config combos[NCOMBOS];\n'+r'''
static int runtime_combo_cache_read(uint32_t i,struct zmk_runtime_combo_config*c){if(i>=NCOMBOS)return -ENOENT;*c=combos[i];return 0;}
static int zmk_runtime_combo_read_global_settings(struct zmk_runtime_combo_global_settings*g){(void)g;return 0;}
'''+state+body+tapped+r'''
static void reset_engine(void){
    memcpy(combos,defaults,sizeof(combos));pending_count=active_combo_count=0;fully_pressed_combo_idx=-1;
    memset(active_combos,0,sizeof(active_combos));timeout_task_timeout_at=0;
    last_tapped_timestamp=last_combo_timestamp=INT32_MIN;runtime_combo_global_cache_valid=false;
    k_work_init_delayable(&timeout_task,combo_timeout_handler);
}
static int handle(struct zmk_position_state_changed_event*e){return e->data.state?position_state_down(&e->data):position_state_up(&e->data);}
static unsigned pending(void){return pending_count;}
static void slow(unsigned i){combos[i].slow_release_override=ZMK_RUNTIME_COMBO_SLOW_RELEASE_ON;}
static void set_mask(unsigned i,uint32_t mask){combos[i].layer_mask=mask;}
static void set_idle(unsigned i,unsigned idle){combos[i].require_prior_idle_ms=idle;}
'''

TEST=r'''
static void ordinary(struct zmk_position_state_changed_event e){
    unsigned p=e.data.position;assert(p<48);assert(ordinary_down[p]!=e.data.state);ordinary_down[p]=e.data.state;
    if(e.data.state){plain_presses++;store_last_tapped(e.data.timestamp);}else plain_releases++;
}
static void dispatch(struct zmk_position_state_changed_event e){int rc=handle(&e);assert(rc>=0);if(rc==ZMK_EV_EVENT_BUBBLE)ordinary(e);}
static void replay(struct zmk_position_state_changed_event e,bool reraised){if(reraised)dispatch(e);else ordinary(e);}
static void advance(int64_t t){
    assert(t>=now);unsigned loops=0;
    while(timeout_task.scheduled&&timeout_task.deadline<=t){assert(++loops<100);now=MAX(now,timeout_task.deadline);timeout_task.scheduled=false;timeout_task.handler(&timeout_task.work);}
    now=t;
}
static void send(unsigned p,bool down,int64_t t){advance(t);dispatch((struct zmk_position_state_changed_event){.data={p,down,t}});}
static void reset(uint8_t l){
    now=0;layer=base_layer=l;combo_presses=combo_releases=plain_presses=plain_releases=flash_presses=flash_releases=0;
    last_combo_id=999;memset(ordinary_down,0,sizeof(ordinary_down));memset(behavior_down,0,sizeof(behavior_down));reset_engine();
}
static void clean(void){assert(!pending()&&!active_combo_count);for(unsigned i=0;i<48;i++)assert(!ordinary_down[i]);for(unsigned i=0;i<128;i++)assert(!behavior_down[i]);assert(combo_presses==combo_releases);assert(plain_presses==plain_releases);}
static void chord(unsigned i,uint8_t l,bool reverse,bool wait){
    reset(l);unsigned n=combos[i].key_position_len;
    for(unsigned j=0;j<n;j++)send(combos[i].key_positions[reverse?n-1-j:j],true,1000+5*j);
    if(wait)advance(1300);
    for(unsigned j=0;j<n;j++)send(combos[i].key_positions[reverse?n-1-j:j],false,(wait?1400:1040)+5*j);
    if(combo_presses!=1||last_combo_id!=i||plain_presses){fprintf(stderr,"Chord failed: slot %u layer %u reverse %u wait %u got %u combo id %u plain %u\n",i,l,reverse,wait,combo_presses,last_combo_id,plain_presses);abort();}
    clean();
#ifdef RUNTIME_ENGINE
    assert(flash_presses==1&&flash_releases==1);
#endif
}
static void rapid(unsigned a,unsigned b,uint8_t l){
    reset(l);send(30,true,1000);send(30,false,1005);
    for(unsigned j=0;j<30;j++){int64_t t=1020+40*j;send(a,true,t);send(b,true,t+10);send(a,false,t+20);send(b,false,t+30);}
    assert(!combo_presses&&plain_presses==61);clean();
}
int main(void){
    unsigned cases=0;
    for(unsigned i=0;i<NCOMBOS;i++)for(unsigned l=0;l<32;l++)if(defaults[i].layer_mask&BIT(l))for(unsigned r=0;r<2;r++){
        chord(i,l,r,false);chord(i,l,r,true);cases+=2;
    }
    /* A complete short chord may be deferred behind a longer candidate. */
    chord(ER,0,false,true);chord(ER,1,true,true);
    /* Repeated ordinary letters, with and without physical overlap, after a prior tap. */
    for(unsigned l=0;l<2;l++){
        rapid(3,4,l);rapid(16,17,l);
        reset(l);for(unsigned j=0;j<30;j++){int64_t t=1000+40*j;send(3,true,t);send(3,false,t+5);send(4,true,t+10);send(4,false,t+15);}assert(!combo_presses&&plain_presses==60);clean();
    }
    /* A lone key must be replayed at timeout and released normally. */
    reset(0);send(3,true,1000);advance(1300);assert(plain_presses==1&&!combo_presses);send(3,false,1310);clean();
    /* A configured mask, not a hardcoded layer, decides eligibility. */
    reset(0);set_mask(FD,BIT(1));send(16,true,1000);send(17,true,1010);send(16,false,1020);send(17,false,1030);assert(!combo_presses&&plain_presses==2);clean();
    reset(0);set_mask(FD,0);send(16,true,1000);send(17,true,1010);assert(combo_presses==1&&layer==12);send(16,false,1020);send(17,false,1030);clean();
    /* Release behavior follows the original slow-release flag, even after a layer change. */
    reset(0);slow(FD);send(16,true,1000);send(17,true,1010);assert(combo_presses==1&&layer==12);send(16,false,1020);assert(combo_releases==0&&layer==12);send(17,false,1030);assert(combo_releases==1&&layer==0);clean();
    /* Deliberate combo after the configured prior idle interval. */
    reset(0);send(30,true,1000);send(30,false,1010);send(16,true,1100);send(17,true,1110);assert(combo_presses==1);send(16,false,1120);send(17,false,1130);clean();
#ifdef RUNTIME_ENGINE
    reset(0);combos[FD].enabled=false;send(16,true,1000);send(17,true,1010);send(16,false,1020);send(17,false,1030);assert(!combo_presses&&plain_presses==2);clean();
#endif
    printf("%u chord/layer/order sequences + timeout, typing, masks, release, prior idle OK\n",cases);
}
'''

if __name__=='__main__':
    with tempfile.TemporaryDirectory() as d:
        p=Path(d)
        for name,body in [('static',static_code()),('runtime',runtime_code())]:
            defs=f'#define NCOMBOS {N}\n#define ER {next(i for i,r in enumerate(rows) if r["name"]=="combo_er_nav3")}\n#define FD {next(i for i,r in enumerate(rows) if r["name"]=="combo_fd_nav")}\n'
            if name=='runtime':defs+='#define RUNTIME_ENGINE 1\n'
            f=p/(name+'.c');f.write_text(defs+COMMON+body+TEST)
            exe=p/name
            subprocess.run(['cc','-std=c11','-O2','-Wall','-Wextra','-Wno-unused-function','-Wno-unused-parameter','-Wno-sign-compare',str(f),'-o',str(exe)],check=True)
            print(name,flush=True)
            subprocess.run([str(exe)],check=True)
