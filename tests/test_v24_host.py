#!/usr/bin/env python3
"""V24 production C host tests. Zephyr target build and physical BLE/erase
are separate validation steps; host adapters do not simulate radio timing."""
from pathlib import Path
import re
from test_v21_3_host import compile_run,STUB,WIDGET_ADAPTER,body
from test_v22_host import FACTORY_STUB,FLASH_STUB
ROOT=Path(__file__).resolve().parents[1]
def src(n):
    return re.sub(r'^#(?:include|pragma) .*$','',(ROOT/n).read_text(),flags=re.M)
H=src('dya/v21/v22/corne_v22.h')
F=src('dya/v21/final/final_policy.h')
R=src('dya/v21/final/recovery.c')
P=src('dya/v21/v22/flash_profiles.inc')
RGB=src('dya/v21/corne_v21.h')
RGB=RGB[RGB.index('static inline bool corne_rgb_valid'):RGB.index('unsigned corne_ht_count')]
VALID=P[P.index('bool corne_flash_valid'):P.index('static void flash_defaults')]
WIRE=src('dya/v34/columns.h')+src('dya/v21/v22/control_wire.h')
MSG=src('dya/v21/v22/message_wire.h')
CLIENT=src('dya/v21/v22/message_client.inc')
WIRE_STUB=r"""
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>
static void sys_put_le32(uint32_t v,uint8_t *p){for(unsigned i=0;i<4;i++)p[i]=v>>(8*i);}
static void sys_put_le16(uint16_t v,uint8_t *p){p[0]=v;p[1]=v>>8;}
static uint32_t sys_get_le32(const uint8_t *p){uint32_t v=0;for(unsigned i=0;i<4;i++)v|=(uint32_t)p[i]<<(8*i);return v;}
static uint16_t sys_get_le16(const uint8_t *p){return p[0]|((uint16_t)p[1]<<8);}
"""
WIRE_TEST=r"""
int main(void){
    uint8_t p[20];struct corne_control_record r;
    for(unsigned i=0;i<6;i++){
        int32_t v[]={0x123456+i,100+i,200+i,300+i,400+i,8,1};
        assert(!corne_control_encode(p,CORNE_CONTROL_FLASH,i,v,0));
        assert(!corne_control_decode(p,&r)&&r.kind==CORNE_CONTROL_FLASH&&r.profile==i&&!memcmp(v,r.v,sizeof(v)));
        p[19]=1;assert(corne_control_decode(p,&r)==-EINVAL);
        assert(!corne_control_encode(p,CORNE_CONTROL_FLASH_RESET,i,NULL,0)&&!corne_control_decode(p,&r));
    }
    int32_t low[]={1,30,1,3600000,0,0,0};
    assert(!corne_control_encode(p,CORNE_CONTROL_FLASH,6,low,0)&&!corne_control_decode(p,&r));
    assert(!memcmp(low,r.v,sizeof low));low[1]=31;
    assert(corne_control_encode(p,CORNE_CONTROL_FLASH,6,low,0)==-ERANGE);
    low[1]=15;low[3]=3600001;
    assert(corne_control_encode(p,CORNE_CONTROL_FLASH,6,low,0)==-ERANGE);
    for(unsigned k=0;k<CORNE_COL_KEYS;k++){
        int32_t v[3];corne_columns_default(k,v);
        assert(!corne_control_encode(p,CORNE_CONTROL_COLUMNS,k,v,0));
        assert(!corne_control_decode(p,&r)&&r.profile==k&&!memcmp(r.v,v,3*sizeof(int32_t)));
    }
    int32_t fade[]={2000,0,0};assert(!corne_control_encode(p,CORNE_CONTROL_COLUMNS,39,fade,0));
    assert(!corne_control_decode(p,&r)&&r.v[0]==2000);
    fade[0]=10001;assert(corne_control_encode(p,CORNE_CONTROL_COLUMNS,39,fade,0)==-ERANGE);
    int32_t rgb[]={1,39,360,100,100,5,100};
    assert(!corne_control_encode(p,CORNE_CONTROL_RGB,0,rgb,0)&&!corne_control_decode(p,&r));
    assert(!memcmp(rgb,r.v,sizeof rgb));
    rgb[2]=65536;assert(corne_control_encode(p,CORNE_CONTROL_RGB,0,rgb,0)==-ERANGE);
    assert(!corne_control_encode(p,CORNE_CONTROL_RESET,0,NULL,123)&&!corne_control_decode(p,&r)&&r.reset_id==123);
    assert(!corne_control_encode(p,CORNE_CONTROL_RESET,0,NULL,123|CORNE_FACTORY_GO)&&!corne_control_decode(p,&r));
    assert(r.reset_id==(123|CORNE_FACTORY_GO));
    assert(corne_control_encode(p,CORNE_CONTROL_RESET,0,NULL,0)==-EINVAL);
    assert(corne_control_encode(p,CORNE_CONTROL_RESET,0,NULL,123|(1u<<30))==-EINVAL);
    assert(corne_control_encode(p,CORNE_CONTROL_RESET,0,NULL,123|(3u<<30))==-EINVAL);
    assert(!corne_control_encode(p,CORNE_CONTROL_FLASH_RESET,70,NULL,0));
    assert(corne_control_encode(p,CORNE_CONTROL_FLASH_RESET,71,NULL,0)==-EINVAL);
    puts("V24 wire: all seven profiles, RGB, reset, malformed and out-of-range records");
}
"""
RECOVERY_STUB=r"""
#define ARG_UNUSED(x) (void)(x)
#define K_NO_WAIT 1
#define K_MSEC(x) (x)
#define K_MUTEX_DEFINE(n) struct k_mutex n
#define K_SEM_DEFINE(n,a,b) int n
#define K_THREAD_DEFINE(...)
#define SETTINGS_STATIC_HANDLER_DEFINE(...)
#define CONFIG_SETTINGS_NVS 1
typedef ssize_t (*settings_read_cb)(void*,void*,size_t);
typedef int atomic_t;
static int atomic_get(const atomic_t *p){return *p;}
static void atomic_set(atomic_t *p,int v){*p=v;}
static void atomic_clear(atomic_t *p){*p=0;}
struct k_spinlock{int held;};typedef int k_spinlock_key_t;
static int k_spin_lock(struct k_spinlock *s){assert(!s->held);s->held=1;return 0;}
static void k_spin_unlock(struct k_spinlock *s,int key){(void)key;assert(s->held);s->held=0;}
static void k_sem_give(int *s){*s=1;}
static int k_sem_take(int *s,int t){(void)t;*s=0;return 0;}
static int64_t now;
static int64_t k_uptime_get(void){return now;}
static void k_sleep(int ms){now+=ms;}
static bool linked=true,sleeping=false;
bool corne_activity_sleep_transition(void){return sleeping;}
bool corne_activity_note_remote(void){return !sleeping;}
bool corne_split_peer_connected(void){return linked;}
static uint32_t sys_rand32_get(void){return 777;}
static int prepare_error,go_error,peer_error,peer_reads,prepare_writes,go_writes;
static uint32_t prepared_id;
int corne_peer_command(unsigned kind,unsigned profile,const int32_t *v,uint32_t id){
    assert(kind==CORNE_CONTROL_RESET&&!profile&&!v);
    if(id&CORNE_FACTORY_GO){go_writes++;assert((id&CORNE_FACTORY_ID_MASK)==prepared_id);return go_error;}
    prepare_writes++;prepared_id=id;return prepare_error;
}
int corne_peer_control_status(unsigned page,int32_t *v){
    assert(page==12);peer_reads++;
    v[0]=prepared_id;v[1]=peer_reads%2?1:2;v[2]=peer_error;v[3]=peer_reads%2;
    return 0;
}
static ssize_t old_read(void *a,void *p,size_t n){assert(!"old recovery record must not be read");return -EIO;}
"""
CENTRAL_TEST=r"""
static void status_check(bool active,int error){
    int32_t v[5];corne_recovery_status(v);
    assert(!!(v[1]&RESET_PENDING)==active&&!!v[3]==active&&v[2]==error&&v[4]==2);
}
int main(void){
    int32_t v[5];
    assert(!ignore_old_recovery("state",12,old_read,NULL));corne_recovery_boot_ready();
    status_check(false,0);assert(!erase&&!boots);
    linked=false;assert(corne_recovery_start(v)==-ENOTCONN);linked=true;
    prepare_error=-EIO;
    assert(!corne_recovery_start(v));status_check(true,0);assert(corne_recovery_start(v)==-EBUSY);
    recovery_step();status_check(false,-EIO);assert(!erase&&!go_writes);
    prepare_error=0;peer_error=-EINVAL;
    assert(!corne_recovery_start(v));recovery_step();status_check(false,-EINVAL);assert(!erase&&!go_writes);
    peer_error=0;go_error=-ETIMEDOUT;
    assert(!corne_recovery_start(v));recovery_step();status_check(false,-ETIMEDOUT);
    assert(!erase&&go_writes==1&&corne_recovery_resume()==-ENOENT);
    /* The actual six-thumb gesture must request a reset only after release. */
    now=100;for(unsigned i=42;i<45;i++)corne_recovery_local_key(i,true);
    uint8_t keys[6]={0,0,0,0,0,0xe0};corne_recovery_remote_keys(keys);
    now=5101;for(unsigned i=42;i<45;i++)corne_recovery_local_key(i,false);
    assert(!gesture_requested);keys[5]=0;corne_recovery_remote_keys(keys);assert(gesture_requested);
    go_error=0;recovery_step();assert(erase==1&&boots==1&&go_writes==2);
    /* Reboot adapter returns; production sys_reboot never returns. */
    status_check(false,-EIO);
    puts("V24 central: no boot reset; failed prepare/read/GO clear pending; six-key release and acknowledged erase");
}
"""
RIGHT_TEST=r"""
int main(void){
    int32_t v[4];assert(corne_recovery_receive(1)==-EAGAIN);
    corne_recovery_boot_ready();assert(!ignore_old_recovery("state",12,old_read,NULL));
    assert(corne_recovery_receive(1|CORNE_FACTORY_GO)==-EINVAL);
    assert(!corne_recovery_receive(1));assert(corne_recovery_pending());assert(corne_recovery_receive(2)==-EBUSY);
    recovery_step();corne_recovery_peer_status(v);
    assert(v[0]==1&&v[1]==RESET_RIGHT&&!v[2]&&!v[3]&&!erase&&!corne_recovery_pending());
    now+=20001;assert(corne_recovery_receive(1|CORNE_FACTORY_GO)==-EINVAL);
    fs.offset=0;assert(!corne_recovery_receive(2));recovery_step();corne_recovery_peer_status(v);
    assert(v[2]==-EINVAL&&!corne_recovery_pending()&&!erase);
    fs.offset=0xec000;assert(!corne_recovery_receive(3));recovery_step();
    assert(corne_recovery_receive(2|CORNE_FACTORY_GO)==-EINVAL);
    assert(!corne_recovery_receive(3|CORNE_FACTORY_GO)&&corne_recovery_pending());
    assert(corne_recovery_receive(3|CORNE_FACTORY_GO)==-EBUSY);
    int64_t before=now;linked=false;recovery_step();
    assert(now-before==5000&&erase==1&&boots==1&&!corne_recovery_pending());
    assert(corne_recovery_receive(3|CORNE_FACTORY_GO)==-EINVAL);
    puts("V24 right: prepare is non-destructive; expired/incorrect GO rejected; one authorized erase despite link loss");
}
"""
FLASH_RIGHT_STUB=r"""
#define K_NO_WAIT 1
#define K_MSGQ_DEFINE(n,size,count,align) int n
static int k_msgq_get(int *q,void *p,int timeout){return -EAGAIN;}
static int k_msgq_put(int *q,const void *p,int timeout){return 0;}
struct k_work {void (*run)(struct k_work*);};
#define K_WORK_DEFINE(n,fn) struct k_work n={fn}
static int submit_error;
static struct k_work *queued;
static int k_work_submit(struct k_work *w){if(submit_error)return submit_error;queued=w;return 1;}
static bool reset_busy;
bool corne_recovery_pending(void){return reset_busy;}
bool corne_activity_note_remote(void){return !sleeping;}
static void run_job(void){assert(queued);struct k_work *w=queued;queued=NULL;w->run(w);}
"""
FLASH_RIGHT_TEST=r"""
int main(void){
    int32_t expected[6][7],v[7];
    for(unsigned i=0;i<6;i++){
        assert(!corne_flash_get(i,false,expected[i]));
        expected[i][0]=0x220000+i;expected[i][2]=200+i;expected[i][5]=2;
        assert(!corne_flash_remote_record(i,expected[i],false));
        assert(corne_flash_remote_result(i)==-EINPROGRESS);
        assert(corne_flash_remote_record(i,expected[i],false)==-EBUSY);
        run_job();assert(!corne_flash_remote_result(i));
    }
    for(unsigned i=0;i<6;i++){assert(!corne_flash_get(i,false,v));assert(!memcmp(v,expected[i],sizeof v));}
    /* Explicit profile reset must restore compiled values, even with old shared edits. */
    assert(!corne_style_set(9,700));
    assert(!corne_flash_remote_record(0,NULL,true));run_job();
    assert(!corne_flash_get(0,false,v)&&v[2]==500);
    for(unsigned i=1;i<6;i++){assert(!corne_flash_get(i,false,v));assert(!memcmp(v,expected[i],sizeof v));}
    expected[1][2]=900;fail=1;
    assert(!corne_flash_remote_record(1,expected[1],false));run_job();
    assert(corne_flash_remote_result(1)==-EIO);fail=0;
    assert(!corne_flash_get(1,false,v)&&v[2]==201);
    reset_busy=true;assert(corne_flash_remote_record(1,expected[1],false)==-EBUSY);reset_busy=false;
    submit_error=-ENOMEM;assert(corne_flash_remote_record(1,expected[1],false)==-ENOMEM);
    assert(corne_flash_remote_result(1)==-ENOMEM);submit_error=0;
    assert(!corne_flash_remote_record(1,expected[1],false));run_job();
    int count=refreshes;int32_t low[]={1,20,1,30000,0,0,0};
    assert(!corne_flash_remote_record(6,low,false));run_job();
    assert(refreshes==count+1&&corne_low_battery_reminder_enabled()&&corne_low_battery_interval()==30000);
    expected[5][6]=0;assert(!corne_flash_remote_record(5,expected[5],false));run_job();
    assert(!corne_low_battery_reminder_enabled()&&refreshes==count+2);
    puts("V24 independent flashes: all six persist separately; exact reset; full-record busy/failure/ack; reminder policy");
}
"""

GATT_STUB=r"""
#define ARG_UNUSED(x) (void)(x)
#define K_FOREVER 0
#define K_NO_WAIT 1
#define K_MSEC(x) (x)
#define K_MUTEX_DEFINE(n) int n
#define K_SEM_DEFINE(n,a,b) int n
#define K_THREAD_DEFINE(...)
#define BT_CONN_TYPE_LE 1
#define BT_GATT_ITER_STOP 0
#define BT_ATT_ERR_AUTHENTICATION 0x05
#define BT_ATT_ERR_INSUFFICIENT_ENCRYPTION 0x0f
#define BT_ATT_ERR_ATTRIBUTE_NOT_FOUND 0x0a
#define CORNE_UUID(page) (page)
typedef int atomic_t;
static int atomic_get(const atomic_t *p){return *p;}
static void atomic_set(atomic_t *p,int v){*p=v;}
static void atomic_clear(atomic_t *p){*p=0;}
static bool atomic_cas(atomic_t *p,int old,int next){if(*p!=old)return false;*p=next;return true;}
struct k_spinlock {int held;};typedef int k_spinlock_key_t;
static int k_spin_lock(struct k_spinlock *p){assert(!p->held);p->held=1;return 0;}
static void k_spin_unlock(struct k_spinlock *p,int k){assert(p->held);p->held=0;}
int corne_config_stamp(int32_t *v){v[0]=42;return 0;}
static int k_mutex_lock(int *p,int t){return 0;}
static void k_mutex_unlock(int *p){}
static void k_sem_give(int *s){*s=1;}
static void k_sem_take(int *s,int t){*s=0;}
static void k_sleep(int ms);
struct bt_conn {int role,state,security;};
static struct bt_conn connected={1,1,2};
struct bt_uuid {int page;};
struct bt_uuid_128 {struct bt_uuid uuid;};
#define BT_UUID_INIT_128(n) {{(n)}}
struct bt_gatt_read_params {
 uint8_t (*func)(struct bt_conn*,uint8_t,struct bt_gatt_read_params*,const void*,uint16_t);
 unsigned handle_count;
 struct {uint16_t start_handle,end_handle;struct bt_uuid *uuid;} by_uuid;
};
struct bt_gatt_write_params {
 void (*func)(struct bt_conn*,uint8_t,struct bt_gatt_write_params*);
 uint16_t handle,offset,length;const void *data;
};
static int read_calls,write_calls,cancels,read_mode,write_mode,wrong_descriptor,mtu=23;
static struct bt_gatt_read_params *late_read;
static struct bt_gatt_write_params *late_write;
static unsigned slept_ms,complete_after;
static void k_sleep(int ms){
 slept_ms+=ms;
 if(complete_after&&slept_ms>=complete_after){
  complete_after=0;uint8_t data[16]={0};
  sys_put_le32(88,data);
  late_read->by_uuid.start_handle=95;
  late_read->func(&connected,0,late_read,data,sizeof data);
 }
}
static uint8_t last_packet[20];
static int bt_gatt_read(struct bt_conn *c,struct bt_gatt_read_params *p){
 read_calls++;
 if(read_mode==1)return -ENOMEM;
 if(read_mode==2){late_read=p;return 0;}
 uint8_t data[16]={0};
 if(p->by_uuid.uuid->page==59){
  sys_put_le32(wrong_descriptor?0:CORNE_CONTROL_MAGIC,data);
  sys_put_le32(1,data+4);sys_put_le32(20,data+8);sys_put_le32(1,data+12);
 }else {sys_put_le32(77,data);sys_put_le32(2,data+4);}
 p->by_uuid.start_handle=95;
 p->func(c,0,p,data,sizeof data);return 0;
}
static int bt_gatt_write(struct bt_conn *c,struct bt_gatt_write_params *p){
 write_calls++;assert(p->handle==95&&p->offset==0&&p->length==20);
 memcpy(last_packet,p->data,20);
 if(write_mode==1)return -ENOMEM;
 if(write_mode==2){late_write=p;return 0;}
 p->func(c,write_mode==3?0x80:0,p);return 0;
}
static int bt_gatt_get_mtu(struct bt_conn *c){return mtu;}
static void bt_gatt_cancel(struct bt_conn *c,void *p){cancels++;}
static void choose_conn(struct bt_conn *c,void *p){*(struct bt_conn**)p=c;}
static void bt_conn_foreach(int type,void(*fn)(struct bt_conn*,void*),void *p){fn(&connected,p);}
static void bt_conn_unref(struct bt_conn *c){}
static struct bt_conn *bt_conn_ref(struct bt_conn *c){return c;}
#define IS_ENABLED(x) (x)
#define CONFIG_BT_SMP 1
#define BT_SECURITY_L2 2
#define BT_GATT_ITER_CONTINUE 1
#define BT_GATT_CCC_NOTIFY 1
#define BT_GATT_SUBSCRIBE_FLAG_VOLATILE 0
struct bt_gatt_subscribe_params {
 uint8_t (*notify)(struct bt_conn*,struct bt_gatt_subscribe_params*,const void*,uint16_t);
 void (*subscribe)(struct bt_conn*,uint8_t,struct bt_gatt_subscribe_params*);
 uint16_t value_handle,ccc_handle,value;
 int min_security,flags[1];
};
static void atomic_set_bit(int *p,int bit){*p|=1<<bit;}
static int bt_conn_get_security(struct bt_conn *c){return c->security;}
static struct bt_gatt_subscribe_params *subscription;
static int subscriptions,msg_writes,msg_mode;
static uint16_t old_seq;
static int bt_gatt_subscribe(struct bt_conn *c,struct bt_gatt_subscribe_params *p){
 assert(p->ccc_handle==p->value_handle+1&&p->value==1&&p->min_security==2);
 subscription=p;subscriptions++;p->subscribe(c,0,p);return 0;
}
static int bt_gatt_write_without_response(struct bt_conn *c,uint16_t handle,const void *data,uint16_t len,bool sign){
 assert(handle==201&&len==20&&!sign);
 msg_writes++;const uint8_t *p=data;struct corne_control_record r;
 assert(!corne_msg_decode(p,&r));
 uint16_t seq=sys_get_le16(p+18);int32_t values[4]={77,2,0,0};uint8_t answer[20];
 if(msg_mode==1){old_seq=seq;return 0;}
 if(msg_mode==2){
  int32_t stale[4]={999,999,999,999};corne_msg_response(answer,old_seq,0,stale);
  subscription->notify(c,subscription,answer,20);
 }
 if(p[1]!=CORNE_MSG_READ){
  uint8_t canonical[20];memcpy(canonical,p,20);canonical[18]=canonical[19]=0;
  corne_msg_payload_words(canonical,values);
 }
 if(msg_mode==4)values[0]++;
 corne_msg_response(answer,seq,msg_mode==3?-EIO:0,values);
 subscription->notify(c,subscription,answer,20);return 0;
}
"""
GATT_TEST=r"""
int main(void){
 uint8_t p[20];int32_t rgb[]={1,0,0,100,50,3,70};
 assert(!corne_control_encode(p,CORNE_CONTROL_RGB,0,rgb,0));
 assert(!control_send(&connected,p)&&read_calls==1&&write_calls==1);
 assert(!memcmp(last_packet,p,20));
 wrong_descriptor=1;assert(control_send(&connected,p)==-EPROTONOSUPPORT&&write_calls==1);
 wrong_descriptor=0;mtu=22;assert(control_send(&connected,p)==-EMSGSIZE&&write_calls==1);mtu=23;
 read_mode=1;assert(control_send(&connected,p)==-ENOMEM&&!atomic_get(&control_inflight));read_mode=0;
 write_mode=3;assert(control_send(&connected,p)==-EBUSY&&!atomic_get(&control_inflight));
 write_mode=2;assert(control_send(&connected,p)==-ETIMEDOUT&&atomic_get(&control_inflight)&&cancels==1);
 int calls=read_calls;assert(control_send(&connected,p)==-EBUSY&&read_calls==calls);
 late_write->func(&connected,0,late_write);write_mode=0;
 assert(!control_send(&connected,p));
 read_mode=2;assert(control_read_page(&connected,12)==-ETIMEDOUT&&atomic_get(&control_inflight));
 assert(control_send(&connected,p)==-EBUSY);
 late_read->func(&connected,1,late_read,NULL,0);read_mode=0;
 assert(!control_read_page(&connected,12)&&control_values[0]==77&&control_values[1]==2);
 /* Legacy reset's read and write storage remains tested above.
  * Ordinary pages now use the real V27 sequence-matched client. */
 corne_msg_found(&connected,201);assert(corne_msg_known(&connected));
 int old_reads=read_calls,old_writes=write_calls;
 int32_t result[5]={0};assert(!corne_peer_read(8,result));unsigned id=result[0];
 assert(corne_peer_result(id,result)==-EINPROGRESS);
 assert(corne_peer_read(9,result)==-EBUSY&&atomic_get(&control_job_busy));
 control_step();
 assert(!corne_peer_result(id,result)&&result[0]==8&&result[1]==77&&!atomic_get(&control_job_busy));
 assert(corne_peer_result(id+1,result)==-ENOENT);
 assert(subscriptions==1&&msg_writes==1&&read_calls==old_reads&&write_calls==old_writes);
 /* A lost message reply does NOT retain an old ATT request or block the
  * next ticket. A late reply with its old sequence must be ignored. */
 msg_mode=1;slept_ms=0;
 assert(!corne_peer_read(1,result));id=result[0];control_step();
 assert(corne_peer_result(id,result)==-ETIMEDOUT&&slept_ms==5000&&!msg_waiting&&!atomic_get(&control_inflight));
 msg_mode=2;assert(!corne_peer_read(2,result));id=result[0];control_step();
 assert(!corne_peer_result(id,result)&&result[0]==2&&result[1]==77&&subscriptions==1);
 msg_mode=3;assert(!corne_peer_read(51,result));id=result[0];control_step();
 assert(corne_peer_result(id,result)==-EIO);
 /* Normal writes use the message path and compare the actual payload. */
 msg_mode=0;assert(!corne_control_encode(control_job.packet,CORNE_CONTROL_RGB,0,rgb,0));
 control_job.async_read=false;control_job.write=true;control_step();
 assert(!control_job.rc&&read_calls==old_reads&&write_calls==old_writes);
 msg_mode=4;control_step();assert(control_job.rc==-EAGAIN);
 msg_mode=0;corne_msg_lost(&connected);assert(!corne_msg_known(&connected));
 subscription->notify(&connected,subscription,NULL,0);assert(!msg_sub_link);
 corne_msg_found(&connected,201);assert(!corne_peer_read(74,result));id=result[0];control_step();
 assert(!corne_peer_result(id,result)&&result[0]==74&&subscriptions==2);
  int32_t style=0xabcdef;assert(!corne_control_encode(p,CORNE_CONTROL_STYLE,3,&style,0));
 assert(!control_send(&connected,p));
 puts("V27 message client: one subscription, no per-message ATT read/write, timeout release, stale reply rejection, verified writes; legacy reset ATT");
}
"""
SERVER_STUB=r"""
#include <sys/types.h>
#define ARG_UNUSED(x) (void)(x)
#define BT_CONN_ROLE_PERIPHERAL 1
#define BT_CONN_STATE_CONNECTED 1
#define BT_SECURITY_L2 2
#define BT_ATT_ERR_WRITE_NOT_PERMITTED 3
#define BT_ATT_ERR_INVALID_OFFSET 7
#define BT_ATT_ERR_INVALID_ATTRIBUTE_LEN 13
#define BT_GATT_ERR(e) (-(e))
struct bt_conn {int role,state,security;};
struct bt_conn_info {int role,state;};
struct bt_gatt_attr{int unused;};
static int bt_conn_get_info(struct bt_conn *c,struct bt_conn_info *i){i->role=c->role;i->state=c->state;return 0;}
static int bt_conn_get_security(struct bt_conn *c){return c->security;}
static ssize_t bt_gatt_attr_read(struct bt_conn *c,const struct bt_gatt_attr *a,void *buf,uint16_t len,uint16_t offset,const void *value,uint16_t size){
 if(offset>size)return -7;
 if(len>size-offset)len=size-offset;memcpy(buf,(const uint8_t*)value+offset,len);return len;
}
static bool allowed=true,reset_busy;
static unsigned last_kind,last_profile,requests;
static int32_t received[7];
static uint32_t reset_id;
static int result_error;
bool corne_activity_remote_allowed(void){return allowed;}
bool corne_recovery_pending(void){return reset_busy;}
int corne_recovery_receive(uint32_t id){requests++;last_kind=CORNE_CONTROL_RESET;reset_id=id;return result_error;}
int corne_rgb_remote(const int32_t *v){requests++;last_kind=CORNE_CONTROL_RGB;memcpy(received,v,sizeof received);return result_error;}
int corne_style_remote(unsigned index,int32_t value){requests++;last_kind=CORNE_CONTROL_STYLE;last_profile=index;received[0]=value;return result_error;}
int corne_widget_policy_remote(uint32_t packed){requests++;last_kind=CORNE_CONTROL_POLICY;received[0]=packed;return result_error;}
int corne_flash_remote_record(unsigned profile,const int32_t *v,bool reset){requests++;last_kind=reset?CORNE_CONTROL_FLASH_RESET:CORNE_CONTROL_FLASH;last_profile=profile;memcpy(received,v,sizeof received);return result_error;}
"""
SERVER_TEST=r"""
int main(void){
 struct bt_conn c={1,1,2};struct bt_gatt_attr a;
 uint8_t p[20],desc[16];int32_t v[]={0xffffff,2000,100,500,250,2,1};
 assert(control_descriptor(&c,&a,desc,16,0)==16&&sys_get_le32(desc)==CORNE_CONTROL_MAGIC);
 assert(!corne_control_encode(p,CORNE_CONTROL_FLASH,3,v,0));
 c.security=1;assert(control_receive(&c,&a,p,20,0,0)==-3&&!requests);c.security=2;
 assert(control_receive(&c,&a,p,20,0,1)==-3&&!requests);
 assert(control_receive(&c,&a,p,20,1,0)==-7&&!requests);
 assert(control_receive(&c,&a,p,19,0,0)==-13&&!requests);
 p[19]=1;assert(control_receive(&c,&a,p,20,0,0)==-0x81&&!requests);p[19]=0;
 allowed=false;assert(control_receive(&c,&a,p,20,0,0)==-0x80&&!requests);allowed=true;
 reset_busy=true;assert(control_receive(&c,&a,p,20,0,0)==-0x80&&!requests);reset_busy=false;
 assert(control_receive(&c,&a,p,20,0,0)==20&&requests==1&&last_kind==CORNE_CONTROL_FLASH&&last_profile==3&&!memcmp(v,received,sizeof v));
 result_error=-EBUSY;assert(control_receive(&c,&a,p,20,0,0)==-0x80);
 result_error=0;assert(!corne_control_encode(p,CORNE_CONTROL_RESET,0,NULL,1234));
 assert(control_receive(&c,&a,p,20,0,0)==20&&last_kind==CORNE_CONTROL_RESET&&reset_id==1234);
 int32_t color=0x112233;assert(!corne_control_encode(p,CORNE_CONTROL_STYLE,3,&color,0));
 assert(control_receive(&c,&a,p,20,0,0)==20&&last_kind==CORNE_CONTROL_STYLE&&last_profile==3&&received[0]==color);
 int32_t policy[]={1,15,0};assert(!corne_control_encode(p,CORNE_CONTROL_POLICY,0,policy,0));
 assert(control_receive(&c,&a,p,20,0,0)==20&&last_kind==CORNE_CONTROL_POLICY&&received[0]==31);
 assert(corne_control_encode(p,CORNE_CONTROL_STYLE,13,&color,0)==-ERANGE);
 puts("V25 right GATT: encrypted ordinary writes; reset, profiles, style and policy dispatch");
}
"""

def main():
    compile_run("wire",WIRE_STUB+H+RGB+VALID+WIRE+WIRE_TEST)
    for role,test in ((1,CENTRAL_TEST),(0,RIGHT_TEST)):
        stub=FACTORY_STUB.replace('#define IS_ENABLED(x) 1','#define IS_ENABLED(x) (x)')
        compile_run("recovery",stub+f"\n#define CONFIG_ZMK_SPLIT_ROLE_CENTRAL {role}\n"+H+F+RECOVERY_STUB+R+test)
    stub=STUB.replace('#define IS_ENABLED(x) 1','#define IS_ENABLED(x) (x)').replace('#define CONFIG_ZMK_SPLIT_ROLE_CENTRAL 1','#define CONFIG_ZMK_SPLIT_ROLE_CENTRAL 0')
    flash=FLASH_STUB
    compile_run("flash-right",stub+FLASH_RIGHT_STUB+WIDGET_ADAPTER+body('widget_style.inc')+flash+H+P+FLASH_RIGHT_TEST)
    peer=(ROOT/'dya/v21/extended/peer.c').read_text()
    central=peer[peer.index('K_MUTEX_DEFINE(control_mutex);'):peer.index('#else\nextern int corne_battery_read_percent')]
    server=peer[peer.index('static ssize_t control_descriptor('):peer.index('#define CORNE_PAGE(n)')]
    compile_run("gatt-client",WIRE_STUB+H+RGB+VALID+WIRE+MSG+GATT_STUB+CLIENT+central+GATT_TEST)
    compile_run("gatt-server",WIRE_STUB+H+RGB+VALID+WIRE+SERVER_STUB+server+SERVER_TEST)
    assert 'bt_gatt_write(conn,&control_write_params)' in peer
    assert 'BT_GATT_PERM_READ_ENCRYPT|BT_GATT_PERM_WRITE_ENCRYPT' in peer
    assert 'bt_gatt_get_mtu(conn)<CORNE_CONTROL_SIZE+3' in peer
    assert 'flags||bt_conn_get_info' in peer and 'control_decode(buf,&r)' in peer
    assert 'corne_peer_control_status(12,v)' in R
    print("V24 integration guards: acknowledged encrypted full-record write; separate read tickets")
if __name__=='__main__':main()
