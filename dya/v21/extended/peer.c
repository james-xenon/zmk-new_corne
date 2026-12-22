/* SPDX-License-Identifier: MIT. Split messages over the existing link.
 * Legacy ATT remains for the unchanged factory-reset handshake. */
#include <zephyr/kernel.h>
#include <string.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>
#include <zmk/corne_v18_limits.h>
#include "corne_v21.h"
#include "corne_final_api.h"
#include "corne_v22.h"
#include "corne_control_wire.h"
#include "corne_message_wire.h"
#include <zephyr/sys/atomic.h>
#include <errno.h>
#define CORNE_UUID(page) BT_UUID_128_ENCODE(0x6d2ae621,0x4ca0,0x46ae,0x9a33,0x2c6e21000000ULL+(page))
#define CORNE_UUID_PTR(page) BT_UUID_DECLARE_128(CORNE_UUID(page))
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
static void choose_conn(struct bt_conn *conn,void *data){
    struct bt_conn **chosen=data;struct bt_conn_info info;
    /* This board is central to exactly one BLE peer and peripheral to hosts. */
    if(!*chosen&&!bt_conn_get_info(conn,&info)&&info.role==BT_CONN_ROLE_CENTRAL&&info.state==BT_CONN_STATE_CONNECTED)*chosen=bt_conn_ref(conn);
}
#include "corne_message_client.inc"
/* Single worker for messages, legacy reset, and the local stamp.
 * Legacy GATT request storage is used only by factory reset.
 * Every accepted job owns the worker and its
 * parameters until completion. Public RPC read tickets are independent
 * of the internal reset handshake's result buffer. */
K_MUTEX_DEFINE(control_mutex);
static atomic_t control_job_busy;
static struct k_spinlock ticket_lock;
static uint32_t ticket;
static unsigned ticket_page;
static int ticket_status=-ENOENT;
static int32_t ticket_values[4];
K_SEM_DEFINE(control_request,0,1);
K_SEM_DEFINE(control_done,0,1);
static struct {
    unsigned page;
    bool write,async_read;
    uint8_t packet[CORNE_CONTROL_SIZE];
    int32_t values[4];
    int rc;
} control_job;
static struct bt_gatt_read_params control_read_params;
static struct bt_gatt_write_params control_write_params;
static struct bt_uuid_128 control_uuid;
static uint8_t control_wire[CORNE_CONTROL_SIZE];
static int32_t control_values[4];
static uint16_t control_handle;
static int control_error;
static atomic_t control_inflight;

static uint8_t control_read_result(struct bt_conn *conn,uint8_t err,
        struct bt_gatt_read_params *p,const void *data,uint16_t len){
    ARG_UNUSED(conn);
    control_error=err?err==BT_ATT_ERR_AUTHENTICATION||err==BT_ATT_ERR_INSUFFICIENT_ENCRYPTION?-EACCES:
        err==BT_ATT_ERR_ATTRIBUTE_NOT_FOUND?-ENOENT:-EIO:
        !data||len!=16?-EMSGSIZE:0;
    if(!control_error){
        /* In the pinned Zephyr 3.5 parse_read_by_uuid(), start_handle is
         * updated to the actual attribute handle before this callback. */
        control_handle=p->by_uuid.start_handle;
        for(unsigned i=0;i<4;i++)control_values[i]=(int32_t)sys_get_le32((const uint8_t*)data+4*i);
    }
    atomic_clear(&control_inflight);return BT_GATT_ITER_STOP;
}
static void control_write_result(struct bt_conn *conn,uint8_t err,struct bt_gatt_write_params *p){
    ARG_UNUSED(conn);ARG_UNUSED(p);
    control_error=err==0?0:err==0x80?-EBUSY:err==0x81?-EINVAL:err==0x82?-EAGAIN:-EIO;
    atomic_clear(&control_inflight);
}
/* The ordinary public read may outlive the caller's patience. Zephyr
 * 3.5 cancellation does not drain the outstanding ATT request; cancelling
 * it here would discard a valid late response and can stall following
 * commands. Leave ownership with the callback until it completes or the
 * stack tears down the connection. No retries from the firmware. */
#define CORNE_PUBLIC_READ_POLLS 240u /* 12 s nominal, 50 ms sleep */
#define CORNE_CONTROL_POLLS 80u      /* unchanged 4 s control deadline */
static int control_wait(struct bt_conn *conn,void *p,int rc,bool public_read){
    if(rc){atomic_clear(&control_inflight);return rc;}
    for(unsigned i=0;i<(public_read?CORNE_PUBLIC_READ_POLLS:CORNE_CONTROL_POLLS);i++){
        if(!atomic_get(&control_inflight))return control_error;
        k_sleep(K_MSEC(50));
    }
    if(!atomic_get(&control_inflight))return control_error;
    /* Cancellation may call our callback synchronously. If already in
     * RX, leave the buffer owned until that callback actually completes. */
    if(!public_read)bt_gatt_cancel(conn,p);
    return -ETIMEDOUT;
}
static int control_read_page_mode(struct bt_conn *conn,unsigned page,bool public_read){
    if(atomic_get(&control_inflight))return -EBUSY;
    struct bt_uuid_128 u=BT_UUID_INIT_128(CORNE_UUID(page));control_uuid=u;
    control_read_params=(struct bt_gatt_read_params){.func=control_read_result,.handle_count=0,
        .by_uuid={.start_handle=1,.end_handle=0xffff,.uuid=&control_uuid.uuid}};
    control_handle=0;atomic_set(&control_inflight,1);
    return control_wait(conn,&control_read_params,bt_gatt_read(conn,&control_read_params),public_read);
}
static int control_read_page(struct bt_conn *conn,unsigned page){
    return control_read_page_mode(conn,page,false);
}
static int control_send(struct bt_conn *conn,const uint8_t *packet){
    int rc=control_read_page(conn,59);
    if(rc)return rc;
    if((uint32_t)control_values[0]!=CORNE_CONTROL_MAGIC||control_values[1]!=1||
       control_values[2]!=CORNE_CONTROL_SIZE||!control_handle)return -EPROTONOSUPPORT;
    if(packet[1]>=CORNE_CONTROL_STYLE&&!(control_values[3]&1))return -EPROTONOSUPPORT;
    /* Only a Write Request, never Prepare/Execute or Write Command. */
    if(bt_gatt_get_mtu(conn)<CORNE_CONTROL_SIZE+3)return -EMSGSIZE;
    memcpy(control_wire,packet,sizeof(control_wire));
    control_write_params=(struct bt_gatt_write_params){.func=control_write_result,
        .handle=control_handle,.offset=0,.data=control_wire,.length=sizeof(control_wire)};
    atomic_set(&control_inflight,1);
    return control_wait(conn,&control_write_params,bt_gatt_write(conn,&control_write_params),false);
}
static void control_step(void){
    int rc=-ENOTCONN;
    if(!control_job.write&&control_job.page==UINT32_MAX){
        /* Hash flash on this worker, not the already heavily used Studio
         * RPC stack. It is local-only and does not wake the right half. */
        rc=corne_config_stamp(control_job.values);
    }else{
        struct bt_conn *conn=NULL;bt_conn_foreach(BT_CONN_TYPE_LE,choose_conn,&conn);
        if(conn){
            if(control_job.async_read||(control_job.write&&control_job.packet[1]!=CORNE_CONTROL_RESET)){
                rc=corne_message_exchange(conn,control_job.write?control_job.packet:NULL,
                    control_job.page,control_job.values);
                if(!rc&&control_job.write&&!corne_msg_matches_write(control_job.packet,control_job.values))
                    rc=-EAGAIN;
            }else{
                /* The factory-reset prepare/status/GO handshake is unchanged. */
                rc=control_job.write?control_send(conn,control_job.packet):control_read_page(conn,control_job.page);
                if(!rc&&!control_job.write)memcpy(control_job.values,control_values,sizeof(control_job.values));
            }
            bt_conn_unref(conn);
        }
    }
    if(control_job.async_read){
        k_spinlock_key_t key=k_spin_lock(&ticket_lock);
        if(!rc)memcpy(ticket_values,control_job.values,sizeof(ticket_values));
        ticket_status=rc;
        atomic_clear(&control_job_busy);
        k_spin_unlock(&ticket_lock,key);
    }else{
        control_job.rc=rc;k_sem_give(&control_done);
    }
}
static void control_thread(void *a,void *b,void *c){
    ARG_UNUSED(a);ARG_UNUSED(b);ARG_UNUSED(c);
    for(;;){k_sem_take(&control_request,K_FOREVER);control_step();}
}
K_THREAD_DEFINE(corne_control_worker,3072,control_thread,NULL,NULL,NULL,7,0,0);
static int control_run(const uint8_t *packet,unsigned page,int32_t *out){
    if(k_mutex_lock(&control_mutex,K_NO_WAIT))return -EBUSY;
    /* A write/reset has priority over starting a new public read. Drain at
     * most one accepted read. The worker never needs this mutex. */
    for(unsigned i=0;i<90&&atomic_get(&control_job_busy);i++)k_sleep(K_MSEC(50));
    bool legacy=packet?packet[1]==CORNE_CONTROL_RESET:page!=UINT32_MAX;
    if((legacy&&atomic_get(&control_inflight))||!atomic_cas(&control_job_busy,0,1)){
        k_mutex_unlock(&control_mutex);return -EBUSY;
    }
    control_job.async_read=false;control_job.write=packet!=NULL;control_job.page=page;
    if(packet)memcpy(control_job.packet,packet,sizeof(control_job.packet));
    k_sem_give(&control_request);k_sem_take(&control_done,K_FOREVER);
    int rc=control_job.rc;
    if(!rc&&out)memcpy(out,control_job.values,sizeof(control_job.values));
    atomic_clear(&control_job_busy);k_mutex_unlock(&control_mutex);return rc;
}
int corne_peer_command(unsigned kind,unsigned profile,const int32_t *v,uint32_t reset_id){
    uint8_t packet[CORNE_CONTROL_SIZE];int rc=corne_control_encode(packet,kind,profile,v,reset_id);
    return rc?rc:control_run(packet,0,NULL);
}
int corne_peer_control_status(unsigned page,int32_t *v){return control_run(NULL,page,v);}
int corne_cache_stamp(int32_t *v){return control_run(NULL,UINT32_MAX,v);}
int corne_peer_read(unsigned page,int32_t *out){
    if(!corne_msg_page_valid(page))return -ERANGE;
    if(k_mutex_lock(&control_mutex,K_NO_WAIT))return -EBUSY;
    if(!atomic_cas(&control_job_busy,0,1)){
        k_mutex_unlock(&control_mutex);return -EBUSY;
    }
    k_spinlock_key_t key=k_spin_lock(&ticket_lock);
    if(++ticket>INT32_MAX)ticket=1;
    ticket_page=page;ticket_status=-EINPROGRESS;out[0]=ticket;
    k_spin_unlock(&ticket_lock,key);
    control_job.async_read=true;control_job.write=false;control_job.page=page;
    k_sem_give(&control_request);
    k_mutex_unlock(&control_mutex);return 0;
}
int corne_peer_result(unsigned id,int32_t *out){
    k_spinlock_key_t key=k_spin_lock(&ticket_lock);int rc=id==ticket?ticket_status:-ENOENT;
    if(!rc){out[0]=ticket_page;memcpy(out+1,ticket_values,sizeof(ticket_values));}
    k_spin_unlock(&ticket_lock,key);return rc;
}
#else
extern int corne_battery_read_percent(void);
extern void corne_diag_status(int32_t *out);
static int peer_values(unsigned page,int32_t *v){
    memset(v,0,4*sizeof(int32_t));
    if(page==0){struct corne_v18_limits limits=corne_v18_get_limits();v[0]=limits.idle_ms;v[1]=limits.sleep_ms;v[2]=corne_battery_read_percent();v[3]=corne_v21_watchdog_enabled();}
    else if(page==1||page==2){int32_t a[CORNE_V21_RGB_VALUES];int rc=corne_v21_rgb_try_get(a);if(rc)return rc;for(unsigned i=0;i<4;i++)if((page-1)*4+i<CORNE_V21_RGB_VALUES)v[i]=a[(page-1)*4+i];}
    else if(page>=3&&page<=6){int32_t a[CORNE_STYLE_COUNT];corne_style_get(false,a);for(unsigned i=0;i<4;i++)if((page-3)*4+i<CORNE_STYLE_COUNT)v[i]=a[(page-3)*4+i];}
    else if(page==7){corne_radio_status(0,false,v);}
    else if(page==8){corne_stack_get(v);}
    else if(page==9){corne_widget_policy_get(0,v);}
    else if(page==10||page==13){int32_t a[6];if(corne_queue_status(0,a))return -EIO;if(page==10)memcpy(v,a,4*sizeof(int32_t));else{v[0]=a[4];v[1]=a[5];v[2]=CORNE_SERVICE_SCHEMA;}}
    else if(page==11){int32_t a[12];corne_link_status(0,a);v[0]=a[2];v[1]=a[3];v[2]=a[4];v[3]=a[8];}
    else if(page==12){corne_recovery_peer_status(v);}
    else if(page>=16&&page<=50){int32_t a[5];if(corne_raw_get(page-16,a))return -EIO;for(unsigned i=0;i<4;i++)v[i]=a[i];}
    else if(page==51)corne_resources_memory(v);
    else if(page==52)corne_resources_uptime(v);
    else if(page==53)corne_resources_heap(v);
    else if(page==54||page==55)corne_resources_nvs(page==54,v);
    else if(page==56||page==57)corne_resources_cpu(page==57,v);
    else if(page==58)corne_rgb_remote_status(v);
    else if(page==146u)corne_diag_status(v);
    else if(page>=147u&&page<=186u){return corne_columns_get(page-147u,v);}
    else if(page>=187u&&page<=204u){
        for(unsigned j=0;j<4;j++){unsigned i=(page-187u)*4+j;int32_t a[3];v[j]=0;if(i<71u){int rc=corne_columns_get(40u+i,a);if(rc)return rc;v[j]=a[0];}}
    }
    else if(page>=205u&&page<=212u){
        for(unsigned j=0;j<4;j++){int32_t a[3];int rc=corne_columns_get(111u+(page-205u)*4+j,a);if(rc)return rc;v[j]=a[0];}
    }
    else if(page>=213u&&page<=218u){return corne_columns_get(143u+page-213u,v);}
    else if(page>=219u&&page<=221u){
        extern int corne_power_audit_page(unsigned page,int32_t *out);
        return corne_power_audit_page(page-219u,v);
    }

    else if(page>=60&&page<=73){
        unsigned i=(page-60)/2,half=(page-60)%2;
        int32_t a[CORNE_FLASH_FIELDS];if(corne_flash_get(i,false,a))return -EIO;
        for(unsigned j=0;j<4;j++)if(half*4+j<CORNE_FLASH_FIELDS)v[j]=a[half*4+j];
        if(half)v[3]=corne_flash_remote_result(i);
    }
    else if(page==CORNE_MSG_RGB_PAGE||(page>=CORNE_MSG_FLASH_PAGE&&page<=CORNE_MSG_LAST_PAGE)){
        int32_t a[7];uint8_t packet[20];int rc;
        if(page==CORNE_MSG_RGB_PAGE){
            rc=corne_v21_rgb_get(a);
            if(!rc)rc=corne_control_encode(packet,CORNE_CONTROL_RGB,0,a,0);
        }else{
            unsigned i=page-CORNE_MSG_FLASH_PAGE;
            rc=corne_flash_get(i,false,a);
            if(!rc)rc=corne_control_encode(packet,CORNE_CONTROL_FLASH,i,a,0);
            if(!rc)sys_put_le16((uint16_t)corne_flash_remote_result(i),packet+18);
        }
        if(rc)return rc;
        corne_msg_payload_words(packet,v);
    }
    else return -ERANGE;
    return 0;
}
static ssize_t peer_page(struct bt_conn *conn,const struct bt_gatt_attr *attr,void *buf,uint16_t len,uint16_t offset){
    int32_t v[4];int rc=peer_values((uintptr_t)attr->user_data,v);
    if(rc)return BT_GATT_ERR(BT_ATT_ERR_UNLIKELY);
    uint8_t data[16];for(unsigned i=0;i<4;i++)sys_put_le32((uint32_t)v[i],data+4*i);
    return bt_gatt_attr_read(conn,attr,buf,len,offset,data,sizeof(data));
}
#include "corne_message_server.inc"

/* Encrypted split link; validate the full command before enqueueing.
 * The right half has one bonded split central. No flash operations in RX. */
static ssize_t control_descriptor(struct bt_conn *conn,const struct bt_gatt_attr *attr,
        void *buf,uint16_t len,uint16_t offset){
    uint8_t data[16]={0};sys_put_le32(CORNE_CONTROL_MAGIC,data);
    sys_put_le32(1,data+4);sys_put_le32(CORNE_CONTROL_SIZE,data+8);sys_put_le32(1,data+12);
    return bt_gatt_attr_read(conn,attr,buf,len,offset,data,sizeof(data));
}
static ssize_t control_receive(struct bt_conn *conn,const struct bt_gatt_attr *attr,
        const void *buf,uint16_t len,uint16_t offset,uint8_t flags){
    ARG_UNUSED(attr);
    struct bt_conn_info info;
    if(flags||bt_conn_get_info(conn,&info)||info.role!=BT_CONN_ROLE_PERIPHERAL||
       info.state!=BT_CONN_STATE_CONNECTED||bt_conn_get_security(conn)<BT_SECURITY_L2)
        return BT_GATT_ERR(BT_ATT_ERR_WRITE_NOT_PERMITTED);
    if(offset)return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
    if(len!=CORNE_CONTROL_SIZE)return BT_GATT_ERR(BT_ATT_ERR_INVALID_ATTRIBUTE_LEN);
    struct corne_control_record r;
    int rc=corne_control_decode(buf,&r);
    if(rc)return BT_GATT_ERR(0x81);
    extern bool corne_activity_remote_allowed(void);
    if(!corne_activity_remote_allowed())return BT_GATT_ERR(0x80);
    if(r.kind==CORNE_CONTROL_RESET)rc=corne_recovery_receive(r.reset_id);
    else if(corne_recovery_pending())rc=-EBUSY;
    else if(r.kind==CORNE_CONTROL_RGB)rc=corne_rgb_remote(r.v);
    else if(r.kind==CORNE_CONTROL_STYLE)rc=corne_style_remote(r.profile,r.v[0]);
    else if(r.kind==CORNE_CONTROL_POLICY)rc=corne_widget_policy_remote((uint32_t)r.v[0]|((uint32_t)r.v[1]<<1)|((uint32_t)r.v[2]<<7));
    else rc=corne_flash_remote_record(r.profile,r.v,r.kind==CORNE_CONTROL_FLASH_RESET);
    if(rc)return BT_GATT_ERR(rc==-EBUSY?0x80:rc==-EAGAIN?0x82:rc==-EINVAL||rc==-ERANGE?0x81:0x83);
    return len;
}
#define CORNE_PAGE(n) BT_GATT_CHARACTERISTIC(CORNE_UUID_PTR(n),BT_GATT_CHRC_READ,BT_GATT_PERM_READ_ENCRYPT,peer_page,NULL,(void*)(uintptr_t)(n)),
/* Only actual right matrix cells, plus a few reserved slots; generated
 * count is bounded by the Corne matrix (5 rows x 7 columns). */
BT_GATT_SERVICE_DEFINE(corne_v21_readback,
    BT_GATT_PRIMARY_SERVICE(CORNE_UUID_PTR(255)),
    CORNE_PAGE(0) CORNE_PAGE(1) CORNE_PAGE(2) CORNE_PAGE(3) CORNE_PAGE(4) CORNE_PAGE(5) CORNE_PAGE(6) CORNE_PAGE(7) CORNE_PAGE(8) CORNE_PAGE(9) CORNE_PAGE(10) CORNE_PAGE(11) CORNE_PAGE(12) CORNE_PAGE(13)
    CORNE_PAGE(16) CORNE_PAGE(17) CORNE_PAGE(18) CORNE_PAGE(19) CORNE_PAGE(20) CORNE_PAGE(21) CORNE_PAGE(22)
    CORNE_PAGE(23) CORNE_PAGE(24) CORNE_PAGE(25) CORNE_PAGE(26) CORNE_PAGE(27) CORNE_PAGE(28) CORNE_PAGE(29)
    CORNE_PAGE(30) CORNE_PAGE(31) CORNE_PAGE(32) CORNE_PAGE(33) CORNE_PAGE(34) CORNE_PAGE(35) CORNE_PAGE(36)
    CORNE_PAGE(37) CORNE_PAGE(38) CORNE_PAGE(39) CORNE_PAGE(40) CORNE_PAGE(41) CORNE_PAGE(42) CORNE_PAGE(43)
    CORNE_PAGE(44) CORNE_PAGE(45) CORNE_PAGE(46) CORNE_PAGE(47) CORNE_PAGE(48) CORNE_PAGE(49) CORNE_PAGE(50)
    CORNE_PAGE(51) CORNE_PAGE(52) CORNE_PAGE(53) CORNE_PAGE(54) CORNE_PAGE(55) CORNE_PAGE(56) CORNE_PAGE(57) CORNE_PAGE(58)
    CORNE_PAGE(60) CORNE_PAGE(61) CORNE_PAGE(62) CORNE_PAGE(63) CORNE_PAGE(64) CORNE_PAGE(65) CORNE_PAGE(66) CORNE_PAGE(67) CORNE_PAGE(68) CORNE_PAGE(69) CORNE_PAGE(70) CORNE_PAGE(71) CORNE_PAGE(72) CORNE_PAGE(73)
    BT_GATT_CHARACTERISTIC(CORNE_UUID_PTR(59),BT_GATT_CHRC_READ|BT_GATT_CHRC_WRITE,
        BT_GATT_PERM_READ_ENCRYPT|BT_GATT_PERM_WRITE_ENCRYPT,control_descriptor,control_receive,NULL)
);
#endif
