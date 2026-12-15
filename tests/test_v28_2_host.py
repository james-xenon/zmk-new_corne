#!/usr/bin/env python3
"""Layer flash mapping: pure-C range checks, patch anchors, reset and transport guards."""
from pathlib import Path
import tempfile, subprocess, unittest, sys
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'scripts'))
from install_v21_extended import extend_widget
from install_v22 import flash_widget
from install_v28_2 import patch_widget,patch_behavior
class LayerFlashTests(unittest.TestCase):
 def test_route_encoding(self):
  code=r"""
#include <assert.h>
#include "layer_flash_map.h"
int main(void){
 for(unsigned on=0;on<=7;on++)for(unsigned off=0;off<=7;off++){
  unsigned v=corne_layer_flash_pack(on,off);
  assert(corne_layer_flash_byte_valid(v));
  assert(corne_layer_flash_unpack(v,true)==on);
  assert(corne_layer_flash_unpack(v,false)==off);
 }
 assert(!corne_layer_flash_byte_valid(0x80));
 assert(!corne_layer_flash_byte_valid(0x08));
 assert(!corne_layer_flash_trigger(0,false));
 assert(corne_layer_flash_trigger(0,true));
 assert(!corne_layer_flash_trigger(1,true));
 for(unsigned i=2;i<=7;i++){
  assert(corne_layer_flash_trigger(i,false));
  assert(corne_layer_flash_param(i,true)==0x100+i-2);
 }
 assert(corne_layer_flash_param(0,true)==1);
 assert(corne_layer_flash_param(0,false)==0);
}
"""
  with tempfile.TemporaryDirectory() as d:
   p=Path(d);(p/'test.c').write_text(code)
   subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-I',str(ROOT/'dya/v21/v28'),str(p/'test.c'),'-o',str(p/'test')],check=True)
   subprocess.run([str(p/'test')],check=True)
 def test_widget_patch(self):
  old=(ROOT/'patches/ws2812_widget.c').read_text()
  for role in ['left','right']:
   s=patch_widget(flash_widget(extend_widget(old)),role)
   self.assertEqual(s.count('#include "corne_layer_flash.inc"'),1)
   self.assertIn('corne_layer_flash_param(route,state)',s)
   self.assertIn('layer_should_trigger(ev->layer,ev->state)',s)
   self.assertIn('suppress_window_active()',s)
 def test_persistence_reset_and_bounds(self):
  s=(ROOT/'dya/v21/v28/layer_flash.inc').read_text()
  rpc=(ROOT/'dya/v21/corne_v21_rpc.c').read_text()
  self.assertIn('settings_save_one("corne_layer_flash/map2"',s)
  self.assertIn('settings_save_one("corne_layer_flash/map2",empty',s)
  self.assertIn('if(!rc)corne_layer_flash_publish(values)',s)
  self.assertIn('rc=corne_layer_flash_reset();if(rc)goto end;',rpc)
  self.assertIn('q.index>=32',rpc)
  self.assertIn('q.op==51',rpc)
  self.assertIn('r->values[5]=8u|16u|32u',rpc)
if __name__=='__main__':unittest.main()
