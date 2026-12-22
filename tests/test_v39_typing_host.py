#!/usr/bin/env python3
from pathlib import Path
import sys,subprocess,tempfile
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'scripts'))
from install_v39_typing import guard_static,guard_runtime,GUARD
s=guard_static("static bool combo_active_on_layer(const struct combo_cfg *combo, uint8_t layer) {\n return !combo->layer_mask || (combo->layer_mask & (1u<<layer));\n}\n")
code='#include <stdint.h>\n#include <stdbool.h>\n#include <assert.h>\nstruct combo_cfg {int key_position_len;int key_positions[3];uint32_t layer_mask;};\n'+s+'\nint main(void){\n struct combo_cfg c={2,{3,4},3};assert(!combo_active_on_layer(&c,0));assert(combo_active_on_layer(&c,1));\n c.layer_mask=0;assert(!combo_active_on_layer(&c,0));assert(combo_active_on_layer(&c,15));\n c.key_positions[0]=17;c.key_positions[1]=16;assert(!combo_active_on_layer(&c,0));assert(combo_active_on_layer(&c,1));\n c.key_positions[0]=4;c.key_positions[1]=5;assert(combo_active_on_layer(&c,0));\n c.key_position_len=3;c.key_positions[0]=3;c.key_positions[1]=4;c.key_positions[2]=5;assert(combo_active_on_layer(&c,0));\n}\n'
with tempfile.TemporaryDirectory() as d:
 p=Path(d);(p/'test.c').write_text(code);subprocess.run(['cc','-std=c11',str(p/'test.c'),'-o',str(p/'test')],check=True);subprocess.run([str(p/'test')],check=True)
print('V39 typing guard: both pairs, reversed order, saved all-layer mask, other layers and other chords OK')

# Exact pinned runtime module source, provided in the user's audit archive.
runtime=guard_runtime((ROOT/'tests/fixtures/v39/runtime_combo.c').read_text())
def function(name):
 import re
 m=re.search(r'static bool '+name+r'\([^;]*?\)\s*\{',runtime,re.S);assert m,name
 start=m.start();i=m.end();depth=1
 while depth:
  depth+=(runtime[i]=='{')-(runtime[i]=='}');i+=1
 return runtime[start:i]+'\n'
code=r"""
#include <stdint.h>
#include <stdbool.h>
#include <assert.h>
#include <limits.h>
#define BIT(n) (1u<<(n))
struct zmk_runtime_combo_config {bool enabled;uint8_t key_position_len;int32_t key_positions[4];uint32_t layer_mask;uint16_t timeout_ms,require_prior_idle_ms;};
struct zmk_runtime_combo_global_settings {uint16_t timeout_ms,require_prior_idle_ms;};
static uint8_t layer,pending_count;
static int64_t last_tapped_timestamp=INT32_MIN,last_combo_timestamp=INT32_MIN;
static struct {struct {int32_t position;int64_t timestamp;} data;} pending_keys[4];
static uint8_t zmk_keymap_highest_layer_active(void){return layer;}
static uint16_t effective_timeout_ms(const struct zmk_runtime_combo_config*c,const struct zmk_runtime_combo_global_settings*g){return c->timeout_ms?c->timeout_ms:g->timeout_ms;}
static uint16_t effective_require_prior_idle_ms(const struct zmk_runtime_combo_config*c,const struct zmk_runtime_combo_global_settings*g){return c->require_prior_idle_ms?c->require_prior_idle_ms:g->require_prior_idle_ms;}
"""+''.join(function(n) for n in ('combo_contains_position','combo_active_on_layer','is_quick_tap','combo_matches_pending'))+r"""
int main(void){
 struct zmk_runtime_combo_config c={true,2,{3,4},3,150,150};struct zmk_runtime_combo_global_settings g={100,100};
 pending_count=2;pending_keys[0].data.position=3;pending_keys[0].data.timestamp=1000;pending_keys[1].data.position=4;pending_keys[1].data.timestamp=1020;
 assert(!combo_matches_pending(&c,&g,1020));layer=1;assert(combo_matches_pending(&c,&g,1020));
 last_tapped_timestamp=950;assert(!combo_matches_pending(&c,&g,1101));last_tapped_timestamp=800;assert(combo_matches_pending(&c,&g,1020));
 c.layer_mask=1;assert(!combo_matches_pending(&c,&g,1020));c.layer_mask=0;assert(combo_matches_pending(&c,&g,1020));
 layer=0;assert(!combo_matches_pending(&c,&g,1020));
 c.key_positions[0]=16;c.key_positions[1]=17;pending_keys[0].data.position=16;pending_keys[1].data.position=17;assert(!combo_matches_pending(&c,&g,1020));
 layer=1;assert(combo_matches_pending(&c,&g,1020));assert(!combo_matches_pending(&c,&g,1150));
 c.enabled=false;assert(!combo_matches_pending(&c,&g,1020));
}
"""
with tempfile.TemporaryDirectory() as d:
 p=Path(d);(p/'test.c').write_text(code);subprocess.run(['cc','-std=c11',str(p/'test.c'),'-o',str(p/'test')],check=True);subprocess.run([str(p/'test')],check=True)
print('V39 runtime completion: exact pinned predicates enforce layer, first-key idle and timeout')
