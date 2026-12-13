/* SPDX-License-Identifier: MIT. On-demand, read-only split status; no CCC,
 * advertising, retries, periodic polling or extra connection. */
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
#define CORNE_UUID(page) BT_UUID_128_ENCODE(0x6d2ae621,0x4ca0,0x46ae,0x9a33,0x2c6e21000000ULL+(page))
#define CORNE_UUID_PTR(page) BT_UUID_DECLARE_128(CORNE_UUID(page))
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
static struct k_spinlock read_lock;
K_MUTEX_DEFINE(read_mutex);
static struct bt_gatt_read_params params;
static struct bt_uuid_128 uuid;
static uint32_t ticket;
static int status=-ENOENT;
static unsigned selected_page;
static int32_t result[4];
static void choose_conn(struct bt_conn *conn,void *data){
    struct bt_conn **chosen=data;struct bt_conn_info info;
    /* This board is central to exactly one BLE peer and peripheral to hosts. */
    if(!*chosen&&!bt_conn_get_info(conn,&info)&&info.role==BT_CONN_ROLE_CENTRAL)*chosen=bt_conn_ref(conn);
}
static uint8_t read_result(struct bt_conn *conn,uint8_t err,struct bt_gatt_read_params *p,const void *data,uint16_t len){
    ARG_UNUSED(conn);ARG_UNUSED(p);k_spinlock_key_t k=k_spin_lock(&read_lock);
    if(err||!data||len!=16)status=-EIO;
    else{for(unsigned i=0;i<4;i++)result[i]=(int32_t)sys_get_le32((const uint8_t*)data+4*i);status=0;}
    k_spin_unlock(&read_lock,k);return BT_GATT_ITER_STOP;
}
int corne_peer_read(unsigned page,int32_t *out){
    if(page>13&&(page<16||page>73||page==59))return -ERANGE;
    k_mutex_lock(&read_mutex,K_FOREVER);k_spinlock_key_t k=k_spin_lock(&read_lock);
    if(status==-EINPROGRESS){k_spin_unlock(&read_lock,k);k_mutex_unlock(&read_mutex);return -EBUSY;}
    if(++ticket>INT32_MAX)ticket=1;out[0]=ticket;selected_page=page;status=-EINPROGRESS;k_spin_unlock(&read_lock,k);
    struct bt_conn *conn=NULL;bt_conn_foreach(BT_CONN_TYPE_LE,choose_conn,&conn);
    int rc=-ENOTCONN;
    if(conn){
        struct bt_uuid_128 u=BT_UUID_INIT_128(CORNE_UUID(page));uuid=u;
        params=(struct bt_gatt_read_params){.func=read_result,.handle_count=0,.by_uuid={.start_handle=1,.end_handle=0xffff,.uuid=&uuid.uuid}};
        rc=bt_gatt_read(conn,&params);bt_conn_unref(conn);
    }
    if(rc){k=k_spin_lock(&read_lock);status=rc;k_spin_unlock(&read_lock,k);}
    k_mutex_unlock(&read_mutex);return rc;
}
int corne_peer_result(unsigned id,int32_t *out){
    k_spinlock_key_t k=k_spin_lock(&read_lock);int rc=id==ticket?status:-ENOENT;
    if(!rc){out[0]=selected_page;for(unsigned i=0;i<4;i++)out[i+1]=result[i];}
    k_spin_unlock(&read_lock,k);return rc;
}
#else
extern int corne_battery_read_percent(void);
static ssize_t peer_page(struct bt_conn *conn,const struct bt_gatt_attr *attr,void *buf,uint16_t len,uint16_t offset){
    unsigned page=(uintptr_t)attr->user_data;int32_t v[4]={0};
    if(page==0){struct corne_v18_limits limits=corne_v18_get_limits();v[0]=limits.idle_ms;v[1]=limits.sleep_ms;v[2]=corne_battery_read_percent();v[3]=corne_v21_watchdog_enabled();}
    else if(page==1||page==2){int32_t a[CORNE_V21_RGB_VALUES];if(corne_v21_rgb_try_get(a))return BT_GATT_ERR(BT_ATT_ERR_UNLIKELY);for(unsigned i=0;i<4;i++)if((page-1)*4+i<CORNE_V21_RGB_VALUES)v[i]=a[(page-1)*4+i];}
    else if(page>=3&&page<=6){int32_t a[CORNE_STYLE_COUNT];corne_style_get(false,a);for(unsigned i=0;i<4;i++)if((page-3)*4+i<CORNE_STYLE_COUNT)v[i]=a[(page-3)*4+i];}
    else if(page==7){corne_radio_status(0,false,v);}
    else if(page==8){corne_stack_get(v);}
    else if(page==9){corne_widget_policy_get(0,v);}
    else if(page==10||page==13){int32_t a[6];if(corne_queue_status(0,a))return BT_GATT_ERR(BT_ATT_ERR_UNLIKELY);if(page==10)memcpy(v,a,4*sizeof(int32_t));else{v[0]=a[4];v[1]=a[5];v[2]=CORNE_SERVICE_SCHEMA;}}
    else if(page==11){int32_t a[12];corne_link_status(0,a);v[0]=a[2];v[1]=a[3];v[2]=a[4];v[3]=a[8];}
    else if(page==12){corne_recovery_peer_status(v);}
    else if(page>=16&&page<=50){int32_t a[5];if(corne_raw_get(page-16,a))return BT_GATT_ERR(BT_ATT_ERR_UNLIKELY);for(unsigned i=0;i<4;i++)v[i]=a[i];}
    else if(page==51)corne_resources_memory(v);
    else if(page==52)corne_resources_uptime(v);
    else if(page==53)corne_resources_heap(v);
    else if(page==54||page==55)corne_resources_nvs(page==54,v);
    else if(page==56||page==57)corne_resources_cpu(page==57,v);
    else if(page==58)corne_rgb_remote_status(v);
    else if(page>=60&&page<=73){
        unsigned i=(page-60)/2,half=(page-60)%2;
        int32_t a[CORNE_FLASH_FIELDS];if(corne_flash_get(i,false,a))return BT_GATT_ERR(BT_ATT_ERR_UNLIKELY);
        for(unsigned j=0;j<4;j++)if(half*4+j<CORNE_FLASH_FIELDS)v[j]=a[half*4+j];
        if(half)v[3]=corne_flash_remote_result(i);
    }
    else return BT_GATT_ERR(BT_ATT_ERR_UNLIKELY);
    uint8_t data[16];for(unsigned i=0;i<4;i++)sys_put_le32((uint32_t)v[i],data+4*i);
    return bt_gatt_attr_read(conn,attr,buf,len,offset,data,sizeof(data));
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
);
#endif
