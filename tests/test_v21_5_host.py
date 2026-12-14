#!/usr/bin/env python3
"""Compile actual V21.5 policy/queue source with host adapters, verify port anchors.
Not a Zephyr/ARM build, BLE simulation or physical hardware test."""
from pathlib import Path
import re,sys
from test_v21_3_host import STUB,compile_run
ROOT=Path(__file__).resolve().parents[1]
SRC=ROOT/'dya/v21/final'
sys.path.insert(0,str(ROOT/'scripts'))
from install_v21_final import central_hook,right_hook,physical_hook,rgb_hook

def body(name):return re.sub(r'^#(?:include|pragma) .*$','',(SRC/name).read_text(),flags=re.M)

POLICY_TEST=r'''
#include <assert.h>
#include <stdio.h>
int main(void){
    uint64_t mask=CORNE_RECOVERY_MASK;
    for(int i=-1;i<=65;i++)assert(corne_queue_valid(i)==(i>=8&&i<=64));
    for(int l=-1;l<=31;l++)for(unsigned it=6;it<150;it++)for(unsigned to=10;to<=400;to+=10)
        assert(corne_latency_valid(l,it,to)==(l>=0&&l<=30&&4*to>(unsigned)(l+1)*it));
    assert(corne_latency_valid(10,6,400));assert(!corne_latency_valid(30,32,100));
    /* Exhaustive thumb subsets cannot trigger an emergency restore. */
    for(unsigned i=0;i<63;i++){
        struct corne_chord c={.since=-1};
        assert(!corne_chord_update(&c,(uint64_t)i<<42,true,0));
        assert(!corne_chord_update(&c,0,true,10000));
    }
    for(int delta=4990;delta<=5010;delta++){
        struct corne_chord c={.since=-1};
        assert(!corne_chord_update(&c,mask, true,100));
        assert(!corne_chord_update(&c,mask&~(UINT64_C(1)<<45),true,100+delta));
        assert(corne_chord_update(&c,0,true,100+delta+1)==(delta>=5000));
        assert(!corne_chord_update(&c,0,true,20000));
    }
    struct corne_chord c={.since=-1};
    assert(!corne_chord_update(&c,mask,true,0));
    assert(!corne_chord_update(&c,mask|1,true,5100));
    assert(!corne_chord_update(&c,0,true,6000));
    assert(!corne_chord_update(&c,mask,true,7000));
    assert(!corne_chord_update(&c,mask,false,13000));
    assert(!corne_chord_update(&c,0,true,13001));
    assert(!corne_chord_update(&c,mask,true,14000));
    assert(corne_chord_update(&c,0,true,19000));
    assert(!corne_chord_update(&c,mask,true,20000));
    assert(!corne_chord_update(&c,0,true,21000));
    puts("policy: queue bounds, BLE timing validation, all incomplete thumb subsets, early/long release, extra key, link loss, repeat OK");
}
'''
QUEUE_ADAPTER=r'''
#undef IS_ENABLED
#define IS_ENABLED(x) (x)
#define CONFIG_ZMK_SPLIT_BLE_CENTRAL_POSITION_QUEUE_SIZE 20
#define CONFIG_ZMK_SPLIT_BLE_CENTRAL_SPLIT_RUN_QUEUE_SIZE 16
#define CONFIG_ZMK_SPLIT_BLE_PERIPHERAL_POSITION_QUEUE_SIZE 20
#define K_NO_WAIT 0
typedef int k_timeout_t;
struct k_msgq {struct k_spinlock lock;unsigned max_msgs,used_msgs,msg_size;char *buffer_start,*buffer_end,*read_ptr,*write_ptr;};
static char mem1[256],mem2[256];
struct k_msgq peripheral_event_msgq={.max_msgs=20,.msg_size=4,.buffer_start=mem1,.buffer_end=mem1+80,.read_ptr=mem1,.write_ptr=mem1};
struct k_msgq zmk_split_central_split_run_msgq={.max_msgs=16,.msg_size=4,.buffer_start=mem2,.buffer_end=mem2+64,.read_ptr=mem2,.write_ptr=mem2};
struct k_msgq position_state_msgq={.max_msgs=20,.msg_size=4,.buffer_start=mem1,.buffer_end=mem1+80,.read_ptr=mem1,.write_ptr=mem1};
static void atomic_inc(atomic_t *x){++*x;}
static bool atomic_cas(atomic_t*x,int old,int next){if(*x!=old)return false;*x=next;return true;}
static int put_failure;
static int k_msgq_put(struct k_msgq*q,const void*d,k_timeout_t t){return put_failure;}
struct k_work {int unused;};
#define K_WORK_DEFINE(n,f) struct k_work n
static int k_work_submit(struct k_work*w){return 0;}
'''
QUEUE_TEST=r'''
int main(void){
    int32_t v[6];assert(!corne_queue_status(0,v)&&v[0]==20&&v[1]==20&&v[2]==20&&v[4]==64);
    assert(corne_queue_set(0,7)==-ERANGE);assert(corne_queue_set(0,65)==-ERANGE);
    fail=1;assert(corne_queue_set(0,40)==-EIO);fail=0;
    assert(!corne_queue_status(0,v)&&v[1]==20&&v[2]==20);
    struct k_msgq*q=queues[0];q->used_msgs=2;q->write_ptr=q->buffer_start+8;
    assert(!corne_queue_set(0,40)&&writes==1);
    assert(!corne_queue_status(0,v)&&v[1]==20&&v[2]==40&&v[3]==2&&q->write_ptr==q->buffer_start+8);
    q->used_msgs=0;assert(!corne_queue_set(0,40)&&writes==1&&q->buffer_end==q->buffer_start+160&&q->read_ptr==q->buffer_start);
    put_failure=-ENOMSG;assert(corne_queue_put(0,q,NULL,0)==-ENOMSG);assert(!corne_queue_status(0,v)&&v[5]==1);
    sleeping=true;assert(corne_queue_set(0,8)==-EBUSY);sleeping=false;
    q->max_msgs=20;atomic_clear(&saved[0]);assert(!load("a",disklen,read_disk,NULL));assert(!corne_queue_status(0,v)&&v[1]==40&&v[2]==40);
    struct corne_service_value bad={99,32};memcpy(disk,&bad,sizeof(bad));disklen=sizeof(bad);
    assert(!load("a",disklen,read_disk,NULL));assert(!corne_queue_status(0,v)&&v[1]==40&&v[2]==40);
    assert(!corne_queue_reset_all());assert(!corne_queue_status(0,v)&&v[1]==20&&v[2]==20&&v[5]==0);
    puts("queue: defaults, invalid bounds, save failure, busy queue preserved, retry, actual capacity, failure counter, reboot load, schema rejection, reset OK");
}
'''


LINK_ADAPTER=r"""
#define BT_CONN_STATE_CONNECTED 1
#define BT_CONN_ROLE_CENTRAL 0
#define BT_HCI_ERR_REMOTE_USER_TERM_CONN 0x13
#define CONFIG_BT_USER_PHY_UPDATE 1
#define CONFIG_BT_USER_DATA_LEN_UPDATE 1
#define K_MSEC(x) (x)
#define K_SECONDS(x) ((x)*1000)
#define MAX(a,b) ((a)>(b)?(a):(b))
struct k_work {int unused;};
struct k_work_delayable {int64_t due;};
#define K_WORK_DELAYABLE_DEFINE(n,f) struct k_work_delayable n
static int k_work_reschedule(struct k_work_delayable*w,int64_t ms){w->due=now+ms;return 0;}
static int k_work_cancel_delayable(struct k_work_delayable*w){w->due=0;return 0;}
struct bt_le_conn_param {uint16_t interval_min,interval_max,latency,timeout;};
struct mock_phy {uint8_t tx_phy,rx_phy;};
struct mock_len {uint16_t tx_max_len;};
struct bt_conn_info {int state,role;struct {uint16_t interval,latency,timeout;struct mock_phy*phy;struct mock_len*data_len;}le;};
struct bt_conn {struct bt_conn_info info;int refs;};
static struct mock_phy phy={1,2};static struct mock_len length={27};
static struct bt_conn conn={.info={.state=1,.role=1,.le={6,10,400,&phy,&length}}};
static struct bt_le_conn_param pending_param;
static int update_error,requests,disconnects;
static bool reset_pending;
bool corne_recovery_pending(void){return reset_pending;}
struct bt_conn*corne_radio_link_get(unsigned i){if(conn.info.state!=1)return NULL;conn.refs++;return &conn;}
static void bt_conn_unref(struct bt_conn*c){assert(c->refs>0);c->refs--;}
static int bt_conn_get_info(struct bt_conn*c,struct bt_conn_info*info){*info=c->info;return 0;}
static int bt_conn_le_param_update(struct bt_conn*c,const struct bt_le_conn_param*p){requests++;pending_param=*p;return update_error;}
static int bt_conn_disconnect(struct bt_conn*c,int why){disconnects++;c->info.state=0;return 0;}
#define BT_CONN_CB_DEFINE(n) struct {void(*connected)(struct bt_conn*,uint8_t);} n
static void negotiate(void){conn.info.le.latency=pending_param.latency;conn.info.le.interval=pending_param.interval_min;conn.info.le.timeout=pending_param.timeout;}
"""
LINK_TEST=r"""
int main(void){
    int32_t v[12];corne_link_boot_ready();assert(!link_work0.due&&!link_work1.due);
    assert(!corne_link_status(0,v)&&v[0]==-1&&v[2]==10&&v[3]==6&&v[4]==400&&v[9]==1&&v[10]==2&&v[11]==27&&!conn.refs);
    assert(corne_link_trial(0,31)==-ERANGE&&!requests);
    reset_pending=true;assert(corne_link_trial(0,15)==-EBUSY&&!requests);reset_pending=false;
    assert(!corne_link_trial(0,15)&&requests==1&&conn.refs==1&&!writes);
    assert(corne_link_confirm(0,true)==-EAGAIN&&!writes);
    negotiate();assert(!corne_link_confirm(0,true)&&writes==1&&!conn.refs);
    assert(!corne_link_status(0,v)&&v[0]==15&&v[2]==15&&v[5]==2);
    assert(!corne_link_trial(0,20)&&writes==1);negotiate();now+=30000;service(0);
    assert(links[0].phase==4&&pending_param.latency==15);negotiate();now+=10000;service(0);
    assert(links[0].phase==3&&!conn.refs&&conn.info.le.latency==15&&!disconnects&&writes==1);
    assert(!corne_link_trial(0,22));negotiate();fail=1;assert(corne_link_confirm(0,true)==-EIO);fail=0;
    negotiate();now+=10000;service(0);assert(conn.info.le.latency==15&&links[0].saved==15&&!conn.refs);
    assert(!corne_link_trial(0,24));negotiate();update_error=-EIO;now+=30000;service(0);
    assert(disconnects==1&&!conn.refs&&links[0].saved==15);update_error=0;conn.info.state=1;conn.info.le.latency=10;
    struct corne_service_value unknown={2,17};memcpy(disk,&unknown,sizeof(unknown));disklen=sizeof(unknown);
    assert(!load("host",disklen,read_disk,NULL)&&links[0].saved==15);
    assert(!corne_link_reset_all()&&links[0].saved==-1&&!conn.refs);
    puts("link adapter: actual values, async readback, no write before confirmation, timeout rollback, storage failure, failed rollback disconnect, schema and reset OK");
}
"""

def main():
    compile_run('final-policy','#include <stdint.h>\n#include <stdbool.h>\n'+body('final_policy.h')+POLICY_TEST)
    for role in (1,0):
        stub=STUB.replace('#define CONFIG_ZMK_SPLIT_ROLE_CENTRAL 1',f'#define CONFIG_ZMK_SPLIT_ROLE_CENTRAL {role}')
        compile_run('final-queue-'+str(role),stub+body('final_policy.h')+QUEUE_ADAPTER+body('queues.c')+QUEUE_TEST)
    compile_run('final-link',STUB+body('final_policy.h')+LINK_ADAPTER+body('link.c')+LINK_TEST)
    central='''K_MSGQ_DEFINE(peripheral_event_msgq, sizeof(struct peripheral_event_wrapper), CONFIG_ZMK_SPLIT_BLE_CENTRAL_POSITION_QUEUE_SIZE, 4);
K_MSGQ_DEFINE(zmk_split_central_split_run_msgq, sizeof(struct central_cmd_wrapper), CONFIG_ZMK_SPLIT_BLE_CENTRAL_SPLIT_RUN_QUEUE_SIZE, 4);
    k_msgq_put(&peripheral_event_msgq, &ev, K_NO_WAIT);
    k_msgq_put(&zmk_split_central_split_run_msgq, &ev, K_NO_WAIT);
    slot->state = PERIPHERAL_SLOT_STATE_OPEN;
    LOG_DBG("[NOTIFICATION] data %p length %u", data, length);
    LOG_HEXDUMP_DBG(slot->position_state, POSITION_STATE_DATA_LEN, "data");
            slot->run_behavior_handle = bt_gatt_attr_value_handle(attr);
'''
    p=central_hook(central);assert 'corne_queue_put(0,' in p and 'corne_queue_put(1,' in p and 'corne_recovery_remote_keys' in p and 'length!=POSITION_STATE_DATA_LEN' in p
    try:central_hook(p)
    except RuntimeError:pass
    else:raise AssertionError('duplicate hook accepted')
    assert 'corne_queue_put(0,' in right_hook('K_MSGQ_DEFINE(position_state_msgq, sizeof(char[POS_STATE_LEN]), CONFIG_ZMK_SPLIT_BLE_PERIPHERAL_POSITION_QUEUE_SIZE, 4);\nk_msgq_put(&position_state_msgq,position_state,K_MSEC(100));')
    assert 'corne_recovery_local_key(position,pressed)' in physical_hook('        raise_zmk_position_state_changed(\n            (struct zmk_position_state_changed){.source = ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL,')
    assert 'V24 factory reset requires the confirmed control channel' in rgb_hook('#include "../corne_v21.h"\n#if !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)\n    if (binding->param1 == CORNE_V21_POLICY_TAG) {')
    rpc=(ROOT/'dya/v21/corne_v21_rpc.c').read_text();assert all(f'case {i}:' in rpc for i in range(31,40))
    assert '#include <zmk/matrix.h>' in (ROOT/'dya/v21/extended/static_records.c').read_text()
    recovery=(SRC/'recovery.c').read_text();assert 'K_WORK_DELAYABLE_DEFINE' not in recovery and 'K_TIMER_DEFINE' not in recovery
    assert recovery.index('rc=right_prepare(id)')<recovery.index('rc=corne_peer_command(CORNE_CONTROL_RESET,0,NULL,id|CORNE_FACTORY_GO)')<recovery.index('return factory_erase(true)')
    assert 'if(rc)return rc;' in recovery[recovery.index('id|CORNE_FACTORY_GO);'):recovery.index('return factory_erase(true)')]
    assert 'settings_save_one(' not in recovery and 'finish_locked' in recovery
    assert 'static int factory_erase(bool execute)' in recovery and 'SYS_INIT(' not in recovery
    assert 'FIXED_PARTITION_ID(storage_partition)' in recovery and 'nvs_clear(fs)' in recovery
    assert 'settings_delete' not in recovery and 'sys_reboot' in recovery
    print('source guards: exact port anchors, no chord timer, acknowledged prepare/GO reset ordering, compile correction and additive RPCs')
if __name__=='__main__':main()
