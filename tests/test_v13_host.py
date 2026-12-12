#!/usr/bin/env python3
"""Compile real V13 activity / behavior C bodies against host API stubs.
Not a Zephyr, Bluetooth, pin-electrical or hardware power test."""
import re
from pathlib import Path
import subprocess
from test_v12_host import P, run_c, battery_test, matrix_test, installer_test

STUB = r'''
#include <stdint.h>
#include <stdbool.h>
#include <errno.h>
#include <assert.h>
#include <setjmp.h>
#include <string.h>
#define IS_ENABLED(x) (x)
#define CONFIG_SHIELD_EYELASH_CORNE_RIGHT TEST_RIGHT
#define CONFIG_SHIELD_EYELASH_CORNE_LEFT (!TEST_RIGHT)
#define CONFIG_SOC_NRF52840 1
#define CONFIG_ZMK_SLEEP 1
#define CONFIG_ZMK_SPLIT 1
#define CONFIG_ZMK_SPLIT_ROLE_CENTRAL (!TEST_RIGHT)
#define CONFIG_ZMK_POINTING 0
#define CONFIG_ZMK_IDLE_TIMEOUT 60000
#define CONFIG_ZMK_IDLE_SLEEP_TIMEOUT 3600000
#define ARG_UNUSED(x) ((void)(x))
#define LOG_MODULE_DECLARE(...)
#define LOG_ERR(...)
#define LOG_WRN(...)
#define ZMK_LISTENER(...)
#define ZMK_SUBSCRIPTION(...)
#define SYS_INIT(...)
#define K_SECONDS(x) (x*1000)
#define K_WORK_DEFINE(n,fn) static struct k_work n
#define K_TIMER_DEFINE(n,fn,arg) static struct k_timer n
#define DT_CHOSEN(x) 0
#define DEVICE_DT_GET(x) (&dev)
struct k_work {int unused;}; struct k_timer {int unused;}; struct device {int unused;}; static struct device dev;
typedef int zmk_event_t; typedef int atomic_t; typedef int atomic_val_t;
static int atomic_get(const atomic_t *a){return *a;}
static int atomic_set(atomic_t *a,int v){int old=*a;*a=v;return old;}
static int atomic_inc(atomic_t *a){return (*a)++;}
enum zmk_activity_state{ZMK_ACTIVITY_ACTIVE,ZMK_ACTIVITY_IDLE,ZMK_ACTIVITY_SLEEP};
struct zmk_activity_state_changed{enum zmk_activity_state state;};
static int rgb_save_rc,widget_save_rc,rgb_saves,widget_saves,plug_during_save,activity_during_save;
static int event_rc,pm_rc,pre_rc,final_rc,suspends,resumes,arms,offs,irq_depth,submits;
static bool ready=true,wake=true,wake_enable_ok=true,pm_activity=false,event_activity=false,final_usb=false;
static int64_t now;
static jmp_buf off_jump;
static struct {unsigned int USBREGSTATUS,RESETREAS;} power;
static struct {unsigned int OUT,DIR;} p0;
static struct {unsigned int ENABLE;} spi;
#define NRF_POWER (&power)
#define NRF_P0 (&p0)
#define NRF_SPIM3 (&spi)
static int64_t k_uptime_get(void){return now;}
static uint32_t k_uptime_get_32(void){return (uint32_t)now;}
static int note_activity(void);
enum zmk_activity_state zmk_activity_get_state(void);
static int raise_zmk_activity_state_changed(struct zmk_activity_state_changed e){
 if(e.state==ZMK_ACTIVITY_SLEEP && event_activity){event_activity=false;note_activity();}
 return e.state==ZMK_ACTIVITY_SLEEP?event_rc:0;
}
static int k_work_submit(struct k_work *w){submits++;return 1;}
static void k_timer_start(struct k_timer *t,int a,int b){}
static bool device_is_ready(const struct device *d){return ready;}
static bool pm_device_wakeup_is_enabled(const struct device *d){return wake;}
static bool pm_device_wakeup_enable(const struct device *d,bool en){if(wake_enable_ok)wake=en;return wake_enable_ok;}
int corne_rgb_flush_settings(void){assert(!irq_depth && zmk_activity_get_state()==ZMK_ACTIVITY_SLEEP);rgb_saves++;return rgb_save_rc;}
int corne_widget_flush_settings(void){assert(!irq_depth && rgb_saves>=widget_saves+1);widget_saves++;if(plug_during_save)power.USBREGSTATUS=1;if(activity_during_save)note_activity();return widget_save_rc;}
static int zmk_pm_suspend_devices(void){assert(rgb_saves&&(widget_saves||rgb_save_rc));suspends++;if(pm_activity){pm_activity=false;note_activity();}return pm_rc;}
static void zmk_pm_resume_devices(void){resumes++;}
static unsigned int irq_lock(void){assert(irq_depth==0);irq_depth++;return 0;}
static void irq_unlock(unsigned int key){assert(irq_depth==1);irq_depth--;}
int corne_kscan_sleep_idle(const struct device *d){assert(irq_depth==0);return pre_rc;}
int corne_kscan_prepare_system_off(const struct device *d){assert(irq_depth==1);arms++;if(final_usb)power.USBREGSTATUS=1;return final_rc;}
static void sys_poweroff(void){assert(irq_depth==1);offs++;longjmp(off_jump,1);}
'''
BODY = r'''
static void reset(void){
 rgb_save_rc=widget_save_rc=rgb_saves=widget_saves=plug_during_save=activity_during_save=0;
 event_rc=pm_rc=pre_rc=final_rc=suspends=resumes=arms=offs=irq_depth=submits=0;
 ready=wake=wake_enable_ok=true;pm_activity=event_activity=final_usb=false;power.USBREGSTATUS=0;now=0;
 memset((void*)&corne_sleep_evidence,0,sizeof(corne_sleep_evidence));
 atomic_set(&activity_state,ZMK_ACTIVITY_ACTIVE);atomic_set(&activity_last_uptime,0);
 activity_epoch=manual_pending=manual_sequence=sleep_transition=0;
 retry_after=retry_epoch=retry_sequence=manual_attempts=settings_failures=0;
 p0.OUT=0;p0.DIR=1u<<13;spi.ENABLE=0;
}
static void work(void){if(setjmp(off_jump)==0)activity_work_handler(&activity_work);else irq_depth=0;}
int main(void){
 reset();power.RESETREAS=0x10000;corne_capture_reset_reason();assert(corne_boot_resetreas==0x10000);
 now=1000;work();assert(offs==0&&suspends==0);
 now=61000;work();assert(zmk_activity_get_state()==ZMK_ACTIVITY_IDLE);
 now=3600000;work();assert(offs==1&&suspends==1&&arms==1&&corne_sleep_evidence.stage==CORNE_SLEEP_OFF);
 assert(corne_sleep_evidence.rail_out==0&&corne_sleep_evidence.rail_dir==1&&corne_sleep_evidence.spim3_enable==0);
 reset();now=3600000;power.USBREGSTATUS=1;work();assert(offs==0&&suspends==0);corne_activity_request_sleep();assert(!manual_pending);
 reset();now=3600000;event_rc=-EIO;work();assert(offs==0&&suspends==0&&corne_sleep_evidence.stage==CORNE_SLEEP_EVENT&&!sleep_transition);
 now+=1000;work();assert(corne_sleep_evidence.attempts==1);now+=14000;event_rc=0;work();assert(offs==1);
 reset();now=1000;corne_activity_request_sleep();work();assert(offs==1&&rgb_saves==1&&widget_saves==1);
 reset();now=1000;rgb_save_rc=-EIO;corne_activity_request_sleep();work();assert(!offs&&!suspends&&rgb_saves==1&&widget_saves==1&&corne_sleep_evidence.stage==CORNE_SLEEP_SETTINGS);
 rgb_save_rc=0;now+=1000;work();assert(offs==1&&rgb_saves==2&&widget_saves==2);
 reset();now=3600000;widget_save_rc=-EIO;work();assert(!offs&&!suspends&&rgb_saves==1&&widget_saves==1&&corne_sleep_evidence.stage==CORNE_SLEEP_SETTINGS);
 now+=14999;work();assert(rgb_saves==1);now++;widget_save_rc=0;work();assert(offs==1);
 reset();now=3600000;rgb_save_rc=-EIO;work();assert(!offs&&!suspends);
 now+=15000;work();assert(!offs&&!suspends);now+=15000;work();
 assert(offs==1&&suspends==1&&rgb_saves==3&&corne_sleep_evidence.settings_error==-EIO);
 reset();now=1000;rgb_save_rc=-EIO;corne_activity_request_sleep();work();
 now+=1000;work();now+=1000;work();assert(!offs&&!suspends&&!manual_pending&&rgb_saves==3);
 reset();now=1000;plug_during_save=true;corne_activity_request_sleep();work();assert(!offs&&!suspends&&!manual_pending&&corne_sleep_evidence.stage==CORNE_SLEEP_CANCELLED);
 reset();now=1000;activity_during_save=true;corne_activity_request_sleep();work();assert(!offs&&!suspends&&!manual_pending&&corne_sleep_evidence.stage==CORNE_SLEEP_CANCELLED);
 reset();now=3600000;pm_rc=-EIO;work();assert(offs==0&&suspends==1&&resumes==1&&corne_sleep_evidence.stage==CORNE_SLEEP_PM);
 now+=14999;work();assert(suspends==1);now++;pm_rc=0;work();assert(offs==1);
 reset();now=3600000;pre_rc=-EBUSY;work();assert(offs==0&&suspends==0&&corne_sleep_evidence.stage==CORNE_SLEEP_MATRIX);
 pre_rc=0;now+=1000;work();assert(offs==1&&suspends==1);
 reset();now=3600000;final_rc=-EBUSY;work();assert(offs==0&&resumes==1&&arms==1&&irq_depth==0&&corne_sleep_evidence.stage==CORNE_SLEEP_FINAL);
 final_rc=0;now+=1000;work();assert(offs==1&&arms==2);
 reset();now=3600000;wake=false;work();assert(offs==1&&wake);
 reset();now=3600000;wake=false;wake_enable_ok=false;work();assert(offs==0&&suspends==0&&corne_sleep_evidence.stage==CORNE_SLEEP_WAKE);
 reset();now=3600000;ready=false;work();assert(offs==0&&suspends==0);
 reset();now=1000;corne_activity_request_sleep();assert(submits==1);corne_activity_request_sleep();assert(submits==1);work();assert(offs==1&&arms==1&&corne_sleep_evidence.manual);
 reset();now=1000;corne_activity_request_sleep();note_activity();work();assert(offs==0&&!manual_pending);
 reset();now=1000;corne_activity_request_sleep();pre_rc=-EBUSY;work();assert(suspends==0&&manual_pending);
 now+=1000;work();now+=1000;work();assert(!manual_pending&&offs==0&&corne_sleep_evidence.attempts==3);
 pre_rc=0;corne_activity_request_sleep();work();assert(offs==1);
 reset();now=1000;corne_activity_request_sleep();final_rc=-EBUSY;work();assert(offs==0&&resumes==1&&manual_pending);
 now+=1000;final_rc=0;work();assert(offs==1);
 reset();now=1000;corne_activity_request_sleep();power.USBREGSTATUS=1;work();assert(!manual_pending&&offs==0);
 power.USBREGSTATUS=0;work();assert(offs==0);
 reset();now=3600000;event_activity=true;work();assert(offs==0&&suspends==0&&zmk_activity_get_state()==ZMK_ACTIVITY_ACTIVE);
 reset();now=3600000;pm_activity=true;work();assert(offs==0&&resumes==1&&zmk_activity_get_state()==ZMK_ACTIVITY_ACTIVE);
 reset();now=1000;corne_activity_request_sleep();pm_activity=true;work();assert(!manual_pending&&offs==0&&resumes==1);
 reset();now=3600000;final_usb=true;work();assert(offs==0&&resumes==1&&corne_sleep_evidence.stage==CORNE_SLEEP_CANCELLED);
 reset();now=(int64_t)UINT32_MAX-500;activity_last_uptime=(atomic_val_t)(uint32_t)now;now+=3600000;work();assert(offs==1);
 reset();now=3600000;spi.ENABLE=7;p0.OUT=1u<<13;work();assert(offs==1&&corne_sleep_evidence.spim3_enable==7&&corne_sleep_evidence.rail_out==1);
#if CONFIG_SHIELD_EYELASH_CORNE_RIGHT
 reset();now=1000;corne_activity_request_sleep();assert(!corne_activity_remote_allowed()&&!corne_activity_note_remote());work();assert(offs==1);
 reset();now=3600000;assert(corne_activity_note_remote());work();assert(offs==0);
#endif
 return 0;
}
'''

def activity_test(right):
    # Historical fixed-timeout baseline; the active integrated source is
    # tested with this same BODY and runtime limits in test_v18_host.py.
    legacy=P.parent/'tests/fixtures/v20/v15_activity.c'
    src=re.sub(r'^#include .*\n','',legacy.read_text(),flags=re.M)
    run_c(STUB.replace('TEST_RIGHT',str(int(right)))+src+BODY, 'V15 common sleep + settings barrier: '+('right' if right else 'left'))

BEHAVIOR_STUB = r'''#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <assert.h>
#define IS_ENABLED(x) (x)
#define CONFIG_SHIELD_EYELASH_CORNE_LEFT (!TEST_RIGHT)
#define CONFIG_ZMK_SPLIT 1
#define CONFIG_ZMK_SPLIT_ROLE_CENTRAL (!TEST_RIGHT)
#define ZMK_SPLIT_CENTRAL_PERIPHERAL_COUNT 1
#define BUILD_ASSERT(x,y) _Static_assert(x,y)
#define ZMK_EV_EVENT_BUBBLE 0
#define ZMK_BEHAVIOR_OPAQUE 0
#define BEHAVIOR_LOCALITY_CENTRAL 0
#define BEHAVIOR_LOCALITY_EVENT_SOURCE 1
#define LOG_MODULE_DECLARE(...)
#define LOG_WRN(...)
#define ZMK_LISTENER(...)
#define ZMK_SUBSCRIPTION(...)
#define BEHAVIOR_DT_INST_DEFINE(...)
#define K_WORK_DELAYABLE_DEFINE(n,fn) static struct k_work_delayable n
#define K_MSEC(x) (x)
struct k_work{int unused;}; struct k_work_delayable{int unused;};
struct zmk_behavior_binding{const char *behavior_dev;uint32_t param1,param2;};
struct zmk_behavior_binding_event{int unused;};
struct behavior_driver_api{int locality;int (*binding_pressed)(struct zmk_behavior_binding*,struct zmk_behavior_binding_event);int (*binding_released)(struct zmk_behavior_binding*,struct zmk_behavior_binding_event);};
typedef int atomic_t; typedef int zmk_event_t;
struct zmk_position_state_changed{bool state;};
static struct zmk_position_state_changed pos;
static const struct zmk_position_state_changed *as_zmk_position_state_changed(const zmk_event_t *e){return &pos;}
static int atomic_get(const atomic_t *a){return *a;}
static int atomic_set(atomic_t *a,int v){int old=*a;*a=v;return old;}
static int atomic_inc(atomic_t *a){return (*a)++;}
static bool atomic_cas(atomic_t *a,int old,int v){if(*a!=old)return false;*a=v;return true;}
static int64_t now;
static bool connected,absent,usb,plug_during_delay;
static int status,send_rc,requests,reports,sends,cancels,schedule_count,delay;
static int64_t k_uptime_get(void){return now;}
static int k_work_reschedule(struct k_work_delayable *w,int t){schedule_count++;delay=t;return 0;}
static void k_sleep(int t){now+=t;if(plug_during_delay)usb=true;}
void corne_activity_request_sleep(void){requests++;}
bool is_usb_power_present(void){return usb;}
#if !TEST_RIGHT
static void zmk_endpoints_clear_current(void){reports++;}
bool corne_split_sleep_begin(uint32_t ticket){assert(ticket);return connected;}
int corne_split_sleep_status(uint32_t ticket){assert(ticket);return status;}
void corne_split_sleep_cancel(uint32_t ticket){assert(ticket);cancels++;}
bool corne_split_sleep_peer_absent(void){return absent;}
static int zmk_split_central_invoke_behavior(int src,struct zmk_behavior_binding *b,struct zmk_behavior_binding_event e,bool pressed){assert(src==0&&b->param2&&!pressed);sends++;return send_rc;}
#endif
'''
BEHAVIOR_BODY = r'''
static void reset(void){
 now=0;connected=true;absent=usb=plug_during_delay=false;status=send_rc=requests=reports=sends=cancels=schedule_count=delay=0;
#if !TEST_RIGHT
 central_sleep_busy=central_sleep_cancelled=central_sleep_sequence=0;
 central_sleep_wait_link=false;central_sleep_ticket=0;central_sleep_deadline=0;
#endif
}
static void release_all(void){struct zmk_behavior_binding_event e={0};on_sleep_all_released(NULL,e);}
static void run_all(void){struct k_work w={0};central_sleep_work_handler(&w);}
int main(void){
 reset();usb=true;release_all();assert(!requests&&!sends&&!schedule_count);
#if !TEST_RIGHT
 reset();release_all();assert(sends==1&&central_sleep_busy&&delay==100);release_all();assert(sends==1);
 run_all();assert(requests==0&&delay==100);status=1;run_all();assert(requests==0&&delay==250);
 absent=true;connected=false;run_all();assert(requests==1&&reports==1&&!central_sleep_busy);
 reset();release_all();status=-1;run_all();assert(!requests&&!central_sleep_busy&&cancels==1);
 reset();release_all();now=2001;run_all();assert(!requests&&!central_sleep_busy);
 reset();release_all();status=1;run_all();now=12001;run_all();assert(!requests&&!central_sleep_busy);
 reset();release_all();pos.state=true;corne_sleep_cancel_listener(NULL);run_all();assert(!requests&&!central_sleep_busy);
 reset();connected=false;absent=true;release_all();assert(delay==750&&!sends);run_all();assert(requests==1&&reports==1);
 reset();connected=false;absent=false;release_all();assert(!requests&&!schedule_count&&!central_sleep_busy);
 reset();send_rc=-1;release_all();assert(!requests&&!central_sleep_busy&&cancels==1);
 reset();connected=false;absent=true;release_all();plug_during_delay=true;run_all();assert(!requests&&!central_sleep_busy);
#else
 reset();release_all();assert(delay==750);run_all();assert(requests==1&&!reports);
#endif
 return 0;
}
'''
def behavior_test(right):
    stub=BEHAVIOR_STUB.replace('TEST_RIGHT',str(int(right)))
    src=re.sub(r'^#include .*\n','',(P/'behavior_sleep_all_v10.c').read_text(),flags=re.M)
    run_c(stub+src+BEHAVIOR_BODY.replace('TEST_RIGHT',str(int(right))),'sleep-all delivery: '+('right' if right else 'left'))
    src=re.sub(r'^#include .*\n','',(P/'behavior_sleep_source_v9.c').read_text(),flags=re.M)
    run_c(stub+src+r'''int main(void){struct zmk_behavior_binding_event e={0};on_sleep_pressed(NULL,e);assert(!requests);on_sleep_released(NULL,e);assert(requests==1);return 0;}''','sleep-source: '+('right' if right else 'left'))

def cross_checks():
    import hashlib, importlib.util, yaml
    root=P.parent
    def load(name):
        spec=importlib.util.spec_from_file_location(name, P/(name+'.py'))
        mod=importlib.util.module_from_spec(spec);spec.loader.exec_module(mod);return mod
    install=load('patch_sleep_delivery_v10')
    assert hashlib.sha256((P/'behavior_sleep_all_v10.c').read_bytes()).hexdigest()==install.SLEEP_ALL_V13_SHA256
    assert 'CORNE_MANUAL_SLEEP_V13' in (P/'patch_split_v9.py').read_text()
    for name in ('behavior_sleep_all_v10.c','behavior_sleep_source_v9.c'):
        src=(P/name).read_text()
        assert 'corne_activity_request_sleep();' in src
        assert not re.search(r'\b(?:sys_poweroff|zmk_pm_soft_off)\s*\(\s*\)\s*;',src)
    src=(P/'activity_v8.c').read_text()
    assert src.count('sys_poweroff();')==1 and src.count('K_TIMER_DEFINE(')==1
    assert 'CONFIG_SHIELD_EYELASH_CORNE_RIGHT' not in src
    config=yaml.safe_load((root/'.github/workflows/build.yml').read_text())
    for job in config['jobs'].values():
        for step in job.get('steps',[]):
            if 'run' in step and step.get('shell','').startswith('sh'):
                code=re.sub(r'\$\{\{.*?\}\}', 'stub',step['run'])
                subprocess.run(['sh','-n'],input=code,text=True,check=True)
    print('PASS: common sleep path, replacement SHA256 and workflow shell/YAML')

if __name__=='__main__':
    battery_test();matrix_test(False);matrix_test(True);installer_test()
    activity_test(False);activity_test(True);behavior_test(False);behavior_test(True);cross_checks()
