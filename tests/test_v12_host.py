#!/usr/bin/env python3
"""Host unit tests. Requires Python 3 and GCC; NOT a Zephyr or hardware test."""
from pathlib import Path
import importlib.util
import re
import subprocess
import tempfile
import textwrap

ROOT = Path(__file__).resolve().parents[1]
P = ROOT / 'patches'
spec = importlib.util.spec_from_file_location('driver_patch', P/'patch_sleep_battery_v12.py')
patch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(patch)

def run_c(code, name, extra=()):
    with tempfile.TemporaryDirectory() as td:
        c = Path(td)/'test.c'
        c.write_text(code)
        exe = Path(td)/'test'
        subprocess.run(['gcc','-std=c11','-Wall','-Wextra','-Werror','-Wno-unused-parameter',
                        '-Wno-unused-function','-Wno-unused-variable', '-I',str(P/'battery-percent'),str(c),
                        *map(str,extra),'-o',str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
        print('PASS:',name, flush=True)

def battery_test():
    src = (P/'battery_reporting.c').read_text()
    a = src.index('#define CORNE_BP_EMPTY_MV')
    b = src.index('/* A failed event', a)
    run_c('''#include <stdint.h>
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include "battery_percent.h"
''' + src[a:b] + '''
int main(void) {
    bool seen[101] = {0};
    int previous = 0;
    for (int mv = 1000; mv <= 5500; ++mv) {
        int p = corne_estimate(mv);
        assert(p >= previous && p <= 100);
        seen[p] = true; previous = p;
    }
    for (int i = 0; i <= 100; ++i) assert(seen[i]);
    assert(corne_estimate(3450) == 0);
    assert(corne_estimate(3675) == 5);
    assert(corne_estimate(4038) == 84);
    assert(corne_estimate(4008) == 80);
    assert(corne_estimate(4045) == 85);
    assert(corne_estimate(4139) == 96);
    assert(corne_estimate(4130) == 95);
    assert(corne_estimate(4177) == 100);
    for (int i=0;i<1000;i++) {
       assert(corne_estimate(4008)==80);
       assert(corne_estimate(4038)==84);
    }
    puts("4501 voltage inputs, all 101 SOC values, monotonic, no history");
    return 0;
}
''', 'stateless battery curve', (P/'battery-percent/battery_percent.c',))

def matrix_test(right):
    stub = '''#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <errno.h>
#include <assert.h>
#define IS_ENABLED(x) (x)
#define CONFIG_SHIELD_EYELASH_CORNE_RIGHT TEST_RIGHT
#define CONFIG_SHIELD_EYELASH_CORNE_LEFT (!TEST_RIGHT)
#define CONFIG_ZMK_SLEEP 1
#define USE_INTERRUPTS 1
struct device {void *data; const void *config;};
struct k_work_delayable {int busy;};
struct zmk_debounce_state {bool active;};
struct gpio_dt_spec {int level;};
struct kscan_gpio {struct gpio_dt_spec spec;};
struct kscan_gpio_list {struct kscan_gpio *gpios; size_t len;};
struct kscan_matrix_data {struct k_work_delayable work; struct zmk_debounce_state *matrix_state; struct kscan_gpio_list inputs;};
struct kscan_matrix_config {size_t rows,cols;};
enum pm_device_state {PM_DEVICE_STATE_ACTIVE,PM_DEVICE_STATE_SUSPENDED};
static bool ready=true,wake=true;
static enum pm_device_state pm_state=PM_DEVICE_STATE_ACTIVE;
static int pm_rc=0, arm_rc=0, arms=0;
static bool device_is_ready(const struct device *d){return ready;}
static int k_work_delayable_busy_get(const struct k_work_delayable *w){return w->busy;}
static bool zmk_debounce_is_active(const struct zmk_debounce_state *s){return s->active;}
static bool pm_device_wakeup_is_enabled(const struct device *d){return wake;}
static int pm_device_state_get(const struct device *d,enum pm_device_state *s){*s=pm_state;return pm_rc;}
static int kscan_matrix_interrupt_enable(const struct device *d){++arms;return arm_rc;}
static int gpio_pin_get_dt(const struct gpio_dt_spec *s){return s->level;}
'''
    body = '''
int main(void){
 struct kscan_gpio rows[2]={0}; struct zmk_debounce_state keys[4]={0};
 struct kscan_matrix_data d={.matrix_state=keys,.inputs={rows,2}};
 struct kscan_matrix_config c={2,2}; struct device dev={&d,&c};
 assert(corne_kscan_sleep_idle(&dev)==0); assert(arms==0);
 assert(corne_kscan_prepare_system_off(&dev)==0); assert(arms==1);
 d.work.busy=1; assert(corne_kscan_prepare_system_off(&dev)==-EBUSY); assert(arms==1); d.work.busy=0;
 keys[3].active=true; assert(corne_kscan_sleep_idle(&dev)==-EBUSY); keys[3].active=false;
 ready=false; assert(corne_kscan_prepare_system_off(&dev)==-EIO); ready=true;
 wake=false; assert(corne_kscan_prepare_system_off(&dev)==-EIO); wake=true;
 pm_state=PM_DEVICE_STATE_SUSPENDED; assert(corne_kscan_prepare_system_off(&dev)==-EIO); pm_state=PM_DEVICE_STATE_ACTIVE;
 pm_rc=-EIO; assert(corne_kscan_prepare_system_off(&dev)==-EIO); pm_rc=0;
 arm_rc=-EINVAL; assert(corne_kscan_prepare_system_off(&dev)==-EINVAL); arm_rc=0;
 rows[1].spec.level=1; assert(corne_kscan_prepare_system_off(&dev)==-EBUSY);
 rows[1].spec.level=-EIO; assert(corne_kscan_prepare_system_off(&dev)==-EIO);
 rows[1].spec.level=0; assert(corne_kscan_prepare_system_off(&dev)==0);
 return 0;
}
'''
    run_c(stub.replace('TEST_RIGHT', str(int(right)))+patch.MATRIX_ADD+body, 'matrix guard: 11 scenarios, '+('right' if right else 'left'))

def installer_test():
    # Minimal anchor fixtures, NOT complete upstream dependency trees.
    matrix = '\n'.join(('GPIO_INT_LEVEL_ACTIVE','continue_scan = continue_scan || zmk_debounce_is_active(state);',
                        'static int kscan_matrix_interrupt_enable(const struct device *dev)',
                        'struct k_work_delayable work;',patch.MATRIX_ANCHOR))
    vddh = '\n'.join(('#define VDDHDIV (5)', '.oversampling = 4,', 'drv_data->as.resolution = 12;',
                       *(old for old,_ in patch.VDDH_EDITS)))
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        m=root/patch.MATRIX_REL;v=root/patch.VDDH_REL
        m.parent.mkdir(parents=True);v.parent.mkdir(parents=True)
        m.write_text(matrix);v.write_text('invalid')
        try: patch.main(root)
        except RuntimeError: pass
        else: raise AssertionError('Bad input accepted')
        assert m.read_text()==matrix and v.read_text()=='invalid'
        v.write_text(vddh);patch.main(root);before=(m.read_bytes(),v.read_bytes());patch.main(root)
        assert before==(m.read_bytes(),v.read_bytes())
        assert patch.MATRIX_MARK in m.read_text() and patch.VDDH_MARK in v.read_text()
    print('PASS: installer fail-closed and idempotent on anchor fixtures')

if __name__ == '__main__':
    battery_test();matrix_test(True);matrix_test(False);installer_test()
