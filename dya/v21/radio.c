/* SPDX-License-Identifier: MIT. Per-link TX preferences, no advertising or
 * connection-parameter changes. A lost overridden link uses factory power
 * on reconnect until an explicit request (or the next boot). No polling. */
#include <errno.h>
#include <zephyr/kernel.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/bluetooth/hci_vs.h>
#include <zephyr/net/buf.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/settings/settings.h>
#include <string.h>
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#include <zmk/ble.h>
#endif
#include "corne_v21.h"
#define CORNE_RADIO_COUNT (IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)?2:1)
#define RADIO_STOCK CONFIG_BT_CTLR_TX_PWR_DBM
#define RADIO_UNKNOWN (-128)
static atomic_t desired[CORNE_RADIO_COUNT],applied[CORNE_RADIO_COUNT],fallback[CORNE_RADIO_COUNT],attempted[CORNE_RADIO_COUNT],known[CORNE_RADIO_COUNT],actual_known[CORNE_RADIO_COUNT];
static atomic_t restored;
K_MUTEX_DEFINE(radio_mutex);
extern bool corne_activity_sleep_transition(void);
static bool valid(int32_t v){return v>=0&&v<=RADIO_STOCK;}
static int link_kind(struct bt_conn *conn){
    struct bt_conn_info info;if(bt_conn_get_info(conn,&info))return -1;
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    return info.role==BT_CONN_ROLE_CENTRAL?1:0;
#else
    return info.role==BT_CONN_ROLE_PERIPHERAL?0:-1;
#endif
}
struct pick {unsigned kind;struct bt_conn *conn;};
static void choose(struct bt_conn *conn,void *arg){struct pick *p=arg;if(!p->conn&&link_kind(conn)==(int)p->kind)p->conn=bt_conn_ref(conn);}
static struct bt_conn *link_get(unsigned kind){
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    if(kind==0){unsigned profile=zmk_ble_active_profile_index();if(!zmk_ble_profile_is_connected(profile))return NULL;bt_addr_le_t *addr=zmk_ble_profile_address(profile);return addr?bt_conn_lookup_addr_le(BT_ID_DEFAULT,addr):NULL;}
#endif
    struct pick p={.kind=kind};bt_conn_foreach(BT_CONN_TYPE_LE,choose,&p);return p.conn;
}
struct bt_conn *corne_radio_link_get(unsigned kind){return kind<CORNE_RADIO_COUNT?link_get(kind):NULL;}
static int power(struct bt_conn *conn,bool write,int32_t requested,int32_t *actual){
#if IS_ENABLED(CONFIG_BT_CTLR_TX_PWR_DYNAMIC_CONTROL)
    if(write&&!valid(requested))return -ERANGE;
    uint16_t handle;int rc=bt_hci_get_conn_handle(conn,&handle);if(rc)return rc;
    struct net_buf *cmd,*rsp=NULL;
    if(write){
        cmd=bt_hci_cmd_create(BT_HCI_OP_VS_WRITE_TX_POWER_LEVEL,sizeof(struct bt_hci_cp_vs_write_tx_power_level));if(!cmd)return -ENOMEM;
        struct bt_hci_cp_vs_write_tx_power_level *cp=net_buf_add(cmd,sizeof(*cp));cp->handle_type=BT_HCI_VS_LL_HANDLE_TYPE_CONN;cp->handle=sys_cpu_to_le16(handle);cp->tx_power_level=(int8_t)requested;
        rc=bt_hci_cmd_send_sync(BT_HCI_OP_VS_WRITE_TX_POWER_LEVEL,cmd,&rsp);
        if(!rc){if(rsp->len<sizeof(struct bt_hci_rp_vs_write_tx_power_level))rc=-EIO;else *actual=((struct bt_hci_rp_vs_write_tx_power_level*)rsp->data)->selected_tx_power;net_buf_unref(rsp);}
    }else{
        cmd=bt_hci_cmd_create(BT_HCI_OP_VS_READ_TX_POWER_LEVEL,sizeof(struct bt_hci_cp_vs_read_tx_power_level));if(!cmd)return -ENOMEM;
        struct bt_hci_cp_vs_read_tx_power_level *cp=net_buf_add(cmd,sizeof(*cp));cp->handle_type=BT_HCI_VS_LL_HANDLE_TYPE_CONN;cp->handle=sys_cpu_to_le16(handle);
        rc=bt_hci_cmd_send_sync(BT_HCI_OP_VS_READ_TX_POWER_LEVEL,cmd,&rsp);
        if(!rc){if(rsp->len<sizeof(struct bt_hci_rp_vs_read_tx_power_level))rc=-EIO;else *actual=((struct bt_hci_rp_vs_read_tx_power_level*)rsp->data)->tx_power_level;net_buf_unref(rsp);}
    }
    return rc;
#else
    return -ENOTSUP;
#endif
}
static int32_t preference(unsigned i){return atomic_get(&known[i])?atomic_get(&desired[i]):RADIO_STOCK;}
static int apply(unsigned i,bool write,int32_t value,int32_t *actual){
    struct bt_conn *conn=link_get(i);if(!conn)return -ENOTCONN;
    if(link_kind(conn)!=(int)i){bt_conn_unref(conn);return -ENOTCONN;}
    int rc=power(conn,write,value,actual);bt_conn_unref(conn);if(!rc){atomic_set(&applied[i],*actual);atomic_set(&actual_known[i],1);}return rc;
}
int corne_v21_host_power(bool write,int32_t requested,int32_t *actual){
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    k_mutex_lock(&radio_mutex,K_FOREVER);if(write)atomic_set(&attempted[0],1);
    int rc=apply(0,write,requested,actual);k_mutex_unlock(&radio_mutex);return rc;
#else
    return -ENOTSUP;
#endif
}
static const char *const keys[]={"corne_radio1/a","corne_radio1/b"};
static void auto_work(struct k_work *work){
    ARG_UNUSED(work);if(corne_activity_sleep_transition())return;
    k_mutex_lock(&radio_mutex,K_FOREVER);
    for(unsigned i=0;i<CORNE_RADIO_COUNT;i++)if(preference(i)!=RADIO_STOCK&&!atomic_get(&fallback[i])&&!atomic_get(&attempted[i])){
        int32_t actual;struct bt_conn *c=link_get(i);if(!c)continue;bt_conn_unref(c);
        atomic_set(&attempted[i],1);if(apply(i,true,preference(i),&actual))atomic_set(&fallback[i],1);
    }
    k_mutex_unlock(&radio_mutex);
}
K_WORK_DEFINE(radio_auto,auto_work);
static int load(const char *name,size_t len,settings_read_cb cb,void *arg){
    unsigned i=!strcmp(name,"a")?0:!strcmp(name,"b")?1:2;int32_t v;
    if(i<CORNE_RADIO_COUNT&&len==sizeof(v)&&cb(arg,&v,sizeof(v))==(ssize_t)sizeof(v)&&valid(v)){
        atomic_set(&desired[i],v);atomic_set(&known[i],1);
    }return 0;
}
static int commit(void){atomic_set(&restored,1);for(unsigned i=0;i<CORNE_RADIO_COUNT;i++)if(preference(i)!=RADIO_STOCK){k_work_submit(&radio_auto);break;}return 0;}
SETTINGS_STATIC_HANDLER_DEFINE(corne_radio_v21,"corne_radio1",NULL,load,commit,NULL);
static void connected(struct bt_conn *conn,uint8_t err){
    if(err)return;int i=link_kind(conn);if(i<0||(unsigned)i>=CORNE_RADIO_COUNT)return;
    atomic_clear(&actual_known[i]);
    if(atomic_get(&restored)&&preference(i)!=RADIO_STOCK&&!atomic_get(&fallback[i])&&!atomic_get(&attempted[i]))k_work_submit(&radio_auto);
}
static void disconnected(struct bt_conn *conn,uint8_t reason){
    ARG_UNUSED(reason);int i=link_kind(conn);if(i<0||(unsigned)i>=CORNE_RADIO_COUNT)return;
    atomic_clear(&actual_known[i]);
    if(atomic_get(&attempted[i]))atomic_set(&fallback[i],1);
}
BT_CONN_CB_DEFINE(corne_radio_callbacks)={.connected=connected,.disconnected=disconnected};
int corne_radio_status(unsigned i,bool live,int32_t *v){
    if(i>=CORNE_RADIO_COUNT)return -ERANGE;
    if(live){int32_t actual;k_mutex_lock(&radio_mutex,K_FOREVER);int rc=apply(i,false,0,&actual);if(rc)atomic_clear(&actual_known[i]);k_mutex_unlock(&radio_mutex);}
    v[0]=preference(i);v[1]=atomic_get(&actual_known[i])?atomic_get(&applied[i]):RADIO_UNKNOWN;
    v[2]=RADIO_STOCK;v[3]=atomic_get(&fallback[i]);return 0;
}
int corne_radio_save(unsigned i,int32_t value){
    if(i>=CORNE_RADIO_COUNT||!valid(value))return -ERANGE;
    if(corne_activity_sleep_transition())return -EBUSY;
    k_mutex_lock(&radio_mutex,K_FOREVER);int32_t prev=preference(i),actual;int rc;
    /* Apply first and require controller response; save only after success.
     * Disconnected links can always be reset to compiled defaults. */
    atomic_set(&attempted[i],1);atomic_clear(&fallback[i]);rc=apply(i,true,value,&actual);
    if(rc==-ENOTCONN&&value==RADIO_STOCK)rc=0;
    if(!rc&&prev!=value){rc=value==RADIO_STOCK?settings_delete(keys[i]):settings_save_one(keys[i],&value,sizeof(value));
        if(!rc){atomic_set(&desired[i],value);atomic_set(&known[i],1);}
        else{int32_t ignored;(void)apply(i,true,prev,&ignored);}
    }
    if(rc)atomic_set(&fallback[i],1);
    k_mutex_unlock(&radio_mutex);return rc;
}
#if !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
static atomic_t remote_requested;static atomic_t remote_busy;
static void remote_work(struct k_work *work){ARG_UNUSED(work);int32_t v=atomic_get(&remote_requested);(void)corne_radio_save(0,v);atomic_clear(&remote_busy);}
K_WORK_DEFINE(radio_remote,remote_work);
int corne_radio_remote(int32_t v){if(!valid(v))return -ERANGE;if(!atomic_cas(&remote_busy,0,1))return -EBUSY;atomic_set(&remote_requested,v);int rc=k_work_submit(&radio_remote);if(rc<0)atomic_clear(&remote_busy);return rc<0?rc:0;}
#endif
