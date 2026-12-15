#!/usr/bin/env python3
"""V29 exact record compatibility and independent-interval regression."""
from pathlib import Path
import tempfile, subprocess, unittest, sys, hashlib, json
ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/'dya/v29/tapdance'
sys.path.insert(0,str(ROOT/'scripts'))
from install_v18 import verify,power_sources
from install_v21_extended import extend_widget
from install_v22 import flash_widget
from install_v28_2 import patch_widget
from install_v29_tapdance import digest
class TapDanceTests(unittest.TestCase):
 def test_extended_verification_keeps_all_source_checks(self):
  for central in (True,False):
   with tempfile.TemporaryDirectory() as d:
    base=Path(d)
    for path,data in power_sources(base).items():
     path.parent.mkdir(parents=True,exist_ok=True)
     if path.name=='widget.c':
      data=patch_widget(flash_widget(extend_widget(data.decode())),
                        'left' if central else 'right').encode()
     path.write_bytes(data)
    verify(base,central,True)
    widget=base/'zmk-ws2812-driver/src/widget.c'
    widget.write_bytes(widget.read_bytes()+b'\\n/* unexpected */')
    with self.assertRaises(RuntimeError):verify(base,central,True)
 def test_manifest_and_wire_tags(self):
  spec=json.loads((SRC/'manifest.json').read_text())
  self.assertEqual(spec['commit'],'3ed2c36ed94b16601eeba2ed39a27cc93e9a53ee')
  for rel,h in spec['files'].items():
   self.assertEqual(digest((SRC/rel).read_bytes()),h['after'])
  proto=(SRC/'proto/cormoran/runtime-tapdance/runtime_tapdance.proto').read_text()
  self.assertIn('SetIntervalRequest set_interval = 4;',proto)
  self.assertIn('SetEntryIntervalRequest set_entry_interval = 12;',proto)
  self.assertIn('uint32 interval_override_ms = 6;',proto)
  self.assertIn('bool supports_entry_intervals = 9;',proto)
  engine=(SRC/'src/runtime_tapdance/runtime_tapdance.c').read_text()
  self.assertIn('.interval = config.interval_override_ms ? config.interval_override_ms : zmk_runtime_tapdance_timeout_ms()',engine)
  handler=(SRC/'src/studio/runtime_tapdance_handler.c').read_text()
  self.assertIn('ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED',handler)
 def test_actual_codec_and_setter(self):
  text=(SRC/'src/runtime_tapdance/runtime_tapdance.c').read_text()
  codec=text[text.index('static int decode_entry('):text.index('static int read_raw(')]
  setter=text[text.index('int zmk_runtime_tapdance_set_stage_interval('):text.index('static int migrate_legacy_config(')]
  harness=r"""
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
#include <assert.h>
#define CONFIG_ZMK_RUNTIME_TAPDANCE_NAME_MAX_LEN 24
#define PACKED_SIZE (2+CONFIG_ZMK_RUNTIME_TAPDANCE_NAME_MAX_LEN+38)
#define ZMK_CUSTOM_SETTING_VALUE_TYPE_BYTES 1
struct zmk_custom_setting_behavior_value{uint32_t behavior_id,param1,param2;};
struct zmk_runtime_tapdance_config{
 struct zmk_custom_setting_behavior_value single_binding,double_binding,triple_binding;
 uint16_t interval_override_ms,first_interval_ms,second_interval_ms;
};
struct zmk_custom_setting_value {int type; size_t size; uint8_t bytes_value[64];};
struct zmk_custom_setting {struct zmk_custom_setting_value value;};
static uint32_t sys_get_le32(const uint8_t*p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static void sys_put_le32(uint32_t n,uint8_t*p){for(int i=0;i<4;i++)p[i]=(uint8_t)(n>>(i*8));}
static uint16_t sys_get_le16(const uint8_t*p){return p[0]|(uint16_t)p[1]<<8;}
static void sys_put_le16(uint16_t n,uint8_t*p){p[0]=(uint8_t)n;p[1]=(uint8_t)(n>>8);}
static int zmk_custom_setting_read_into(const struct zmk_custom_setting*e,uint8_t*p,size_t n,size_t*size,void*unused){
 (void)unused;*size=e->value.size;if(*size>n)return -EMSGSIZE;memcpy(p,e->value.bytes_value,*size);return 0;
}
static int validate(const struct zmk_runtime_tapdance_config*c){return c->interval_override_ms<=2000&&c->first_interval_ms<=2000&&c->second_interval_ms<=2000?0:-EINVAL;}
"""
  helpers=r"""
#define K_FOREVER 0
static int tapdance_lock;
static void k_mutex_lock(int *l,int timeout){(void)timeout;assert(!*l);*l=1;}
static void k_mutex_unlock(int*l){assert(*l);*l=0;}
static struct zmk_custom_setting entries[2];
static bool fail_write;
static int read_raw(uint32_t i,struct zmk_runtime_tapdance_config*c){return i<2?decode_entry(&entries[i],c,0,0):-ENOENT;}
static int write_raw_locked(uint32_t i,const struct zmk_runtime_tapdance_config*c,bool persist){
 (void)persist;assert(tapdance_lock);if(fail_write)return -EIO;
 char name[25];int rc=decode_entry(&entries[i],0,name,sizeof(name));if(rc)return rc;
 return encode_entry(name,c,&entries[i].value);
}
"""
  main=r"""
int main(void){
 const char*name="abcdefghijklmnopqrstuvwx";
 struct zmk_runtime_tapdance_config cfg={.single_binding={1,4,0},.double_binding={1,5,0},.triple_binding={1,6,0}};
 assert(!encode_entry(name,&cfg,&entries[0].value));
 assert(entries[0].value.size==62 && entries[0].value.bytes_value[0]==4);
 entries[1]=entries[0];struct zmk_custom_setting old=entries[0];
 struct zmk_runtime_tapdance_config out={0};char actual[25];
 assert(!decode_entry(&entries[0],&out,actual,sizeof(actual)));assert(!strcmp(actual,name));
 assert(out.interval_override_ms==0 && out.triple_binding.param1==6);
 assert(!zmk_runtime_tapdance_set_entry_interval(0,1,true));assert(entries[0].value.size==64);
 assert(!read_raw(0,&out)&&out.interval_override_ms==1);
 assert(!read_raw(1,&out)&&out.interval_override_ms==0);
 assert(!zmk_runtime_tapdance_set_entry_interval(0,2000,true));
 assert(!read_raw(0,&out)&&out.interval_override_ms==2000);
 assert(out.single_binding.param1==4 && out.double_binding.param1==5 && out.triple_binding.param1==6);
 assert(zmk_runtime_tapdance_set_entry_interval(0,2001,true)==-EINVAL);
 assert(zmk_runtime_tapdance_set_entry_interval(0,0xffffffffu,true)==-EINVAL);
 assert(zmk_runtime_tapdance_set_entry_interval(2,100,true)==-ENOENT);
 fail_write=true;assert(zmk_runtime_tapdance_set_entry_interval(0,150,true)==-EIO);
 assert(!read_raw(0,&out)&&out.interval_override_ms==2000);fail_write=false;
 struct zmk_custom_setting bad=entries[0];bad.value.size--;
 assert(decode_entry(&bad,&out,0,0)==-EINVAL);
 bad=entries[0];bad.value.bytes_value[62]=0;bad.value.bytes_value[63]=0;
 assert(decode_entry(&bad,&out,0,0)==-EINVAL);
 assert(!zmk_runtime_tapdance_set_stage_interval(0,1,175,true));
 assert(!zmk_runtime_tapdance_set_stage_interval(0,2,420,true));
 assert(entries[0].value.size==64 && entries[0].value.bytes_value[0]==6);
 assert(!read_raw(0,&out)&&out.interval_override_ms==2000&&out.first_interval_ms==175&&out.second_interval_ms==420);
 assert(out.single_binding.behavior_id==1&&out.double_binding.behavior_id==1&&out.triple_binding.behavior_id==1);
 assert(out.single_binding.param1==4&&out.double_binding.param1==5&&out.triple_binding.param1==6);
 assert(!read_raw(1,&out)&&out.first_interval_ms==0&&out.second_interval_ms==0);
 assert(zmk_runtime_tapdance_set_stage_interval(0,3,100,true)==-EINVAL);
 assert(zmk_runtime_tapdance_set_stage_interval(0,1,2001,true)==-EINVAL);
 assert(!zmk_runtime_tapdance_set_stage_interval(0,1,0,true));
 assert(!zmk_runtime_tapdance_set_stage_interval(0,2,0,true));
 assert(!zmk_runtime_tapdance_set_entry_interval(0,0,true));
 assert(entries[0].value.size==old.value.size);
 assert(!memcmp(entries[0].value.bytes_value,old.value.bytes_value,old.value.size));
 return 0;
}
"""
  with tempfile.TemporaryDirectory() as d:
   p=Path(d);(p/'test.c').write_text(harness+codec+helpers+setter+main)
   subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror',str(p/'test.c'),'-o',str(p/'test')],check=True)
   subprocess.run([str(p/'test')],check=True)
if __name__=='__main__':unittest.main()
