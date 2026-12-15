#!/usr/bin/env python3
from pathlib import Path
import tempfile, subprocess, unittest, sys, json, hashlib
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'scripts'))
from install_v28_2 import patch_widget
from install_v21_extended import extend_widget
from install_v22 import flash_widget

class EventTests(unittest.TestCase):
 def test_table_codec(self):
  with tempfile.TemporaryDirectory() as d:
   p=Path(d)
   (p/'check.c').write_text(r"""
#include <assert.h>
#include <string.h>
#include "event_flash.h"
int main(void){
 uint8_t table[CORNE_EVENT_ROUTES*CORNE_EVENT_BYTES]={0};
 assert(corne_event_table_valid(table));
 assert(corne_event_find(table,0,0)==-1);
 assert(corne_event_valid(1,47,70));
 assert(!corne_event_valid(1,48,70));
 assert(!corne_event_valid(8,0x7fffffffu,7));
 assert(!corne_event_valid(3,0,6));
 assert(!corne_event_valid(9,0,7));
 assert(!corne_event_valid(0,1,0));
 corne_event_pack(table+63*6,8,0x7ffffffeu,70);
 assert(corne_event_id(table+63*6)==0x7ffffffeu);
 assert(corne_event_find(table,8,0x7ffffffeu)==63);
 assert(corne_event_table_valid(table));
 corne_event_pack(table,8,0x7ffffffeu,1);
 assert(!corne_event_table_valid(table));
 memset(table,0,6);
 corne_event_pack(table,3,0,7);
 assert(corne_event_table_valid(table));
 assert(corne_event_find(table,3,0)==0);
 assert(corne_event_find(table,4,0)==-1);
 return 0;
}
""")
   subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-I',str(ROOT/'dya/v30'),str(p/'check.c'),'-o',str(p/'check')],check=True)
   subprocess.run([str(p/'check')],check=True)
 def test_widget_and_rpc(self):
  for role in ('left','right'):
   text=patch_widget(flash_widget(extend_widget((ROOT/'patches/ws2812_widget.c').read_text())),role)
   self.assertIn('#include "corne_event_flash.inc"\n',text)
   self.assertIn('if(ev&&ev->position<48u)corne_event_flash(ev->state?1u:2u,ev->position);',text)
  event=(ROOT/'dya/v30/event_flash.inc').read_text()
  self.assertIn('k_work_schedule(&event_flash_work,K_MSEC(60))',event)
  self.assertNotIn('zmk_behavior_queue_add(',event)
  self.assertIn('if(!atomic_get(&event_routes_active)||!initialized)return;',event)
  rpc=(ROOT/'dya/v21/corne_v21_rpc.c').read_text()
  self.assertIn('case 56:',rpc);self.assertIn('case 57:',rpc)
  self.assertEqual(rpc.count('q.op==55||q.op==57||q.op==59'),2)
  self.assertIn('rc=corne_event_flash_reset();if(rc)goto end;',rpc)
if __name__=='__main__':unittest.main()
