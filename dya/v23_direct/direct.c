/* SPDX-License-Identifier: MIT
 * Direct nice!view UI for pinned ZMK/Zephyr. Hardware driver unchanged.
 */
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/display.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>
#include <zephyr/logging/log.h>
#include <errno.h>
#include <string.h>
#include <zmk/event_manager.h>
#include <zmk/display.h>
#include <zmk/battery.h>
#include <zmk/events/battery_state_changed.h>
#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
#include <zmk/usb.h>
#include <zmk/events/usb_conn_state_changed.h>
#endif
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#include <zmk/ble.h>
#include <zmk/endpoints.h>
#include <zmk/keymap.h>
#include <zmk/wpm.h>
#include <zmk/events/ble_active_profile_changed.h>
#include <zmk/events/endpoint_changed.h>
#include <zmk/events/layer_state_changed.h>
#include <zmk/events/wpm_state_changed.h>
#else
#include <zephyr/random/random.h>
#include <zmk/split/bluetooth/peripheral.h>
#include <zmk/events/split_peripheral_status_changed.h>
#include "corne_direct_art.inc"
#endif
#include "corne_direct_render.h"

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);
BUILD_ASSERT(DT_NODE_HAS_COMPAT(DT_CHOSEN(zephyr_display),sharp_ls0xx),
             "Direct screen supports only the original Sharp driver");
BUILD_ASSERT(DT_PROP(DT_CHOSEN(zephyr_display),width)==CORNE_LCD_WIDTH &&
             DT_PROP(DT_CHOSEN(zephyr_display),height)==CORNE_LCD_HEIGHT,
             "Direct screen expects 160x68 nice!view");
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
BUILD_ASSERT(IS_ENABLED(CONFIG_ZMK_WPM),"Original WPM reporting must remain enabled");
BUILD_ASSERT(CONFIG_ZMK_KEYMAP_LAYER_NAME_MAX_LEN < CORNE_LCD_LABEL_BYTES,
             "Direct screen label buffer too small");
#endif

static const struct device *const panel=DEVICE_DT_GET(DT_CHOSEN(zephyr_display));
static struct k_work_q screen_q;
K_THREAD_STACK_DEFINE(screen_stack,2048); /* stock dedicated queue size */
static struct k_spinlock state_lock;
static atomic_t ready;
static struct corne_lcd_state state;
static uint8_t frame[CORNE_LCD_BYTES],last_frame[CORNE_LCD_BYTES];
static bool last_valid;
#if !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
static const uint8_t *right_art;
#endif

struct k_work_q *zmk_display_work_q(void){return &screen_q;}
bool zmk_display_is_initialized(void){return atomic_get(&ready)!=0;}

static void sample_battery(void){
    uint8_t battery=zmk_battery_state_of_charge();
    bool charging=false;
#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
    charging=zmk_usb_is_powered();
#endif
    k_spinlock_key_t key=k_spin_lock(&state_lock);
    state.battery=battery;state.charging=charging;
    k_spin_unlock(&state_lock,key);
}
static void sample_link(void){
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    enum corne_lcd_link link;
    if(zmk_endpoints_selected().transport==ZMK_TRANSPORT_USB)link=CORNE_LCD_USB;
    else if(zmk_ble_active_profile_is_connected())link=CORNE_LCD_CONNECTED;
    else if(!zmk_ble_active_profile_is_open())link=CORNE_LCD_BONDED;
    else link=CORNE_LCD_OPEN;
    unsigned active=zmk_ble_active_profile_index();
    bool connected[CORNE_LCD_PROFILES]={0},bonded[CORNE_LCD_PROFILES]={0};
    for(unsigned i=0;i<MIN(CORNE_LCD_PROFILES,ZMK_BLE_PROFILE_COUNT);i++){
        connected[i]=zmk_ble_profile_is_connected(i);
        bonded[i]=!zmk_ble_profile_is_open(i);
    }
    k_spinlock_key_t key=k_spin_lock(&state_lock);
    state.link=link;state.active_profile=active<CORNE_LCD_PROFILES?active:UINT8_MAX;
    memcpy(state.connected,connected,sizeof connected);memcpy(state.bonded,bonded,sizeof bonded);
    k_spin_unlock(&state_lock,key);
#else
    enum corne_lcd_link link=zmk_split_bt_peripheral_is_connected()?CORNE_LCD_CONNECTED:CORNE_LCD_BONDED;
    k_spinlock_key_t key=k_spin_lock(&state_lock);
    state.link=link;k_spin_unlock(&state_lock,key);
#endif
}
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
static void sample_layer(void){
    zmk_keymap_layer_index_t idx=zmk_keymap_highest_layer_active();
    const char *label=zmk_keymap_layer_name(zmk_keymap_layer_index_to_id(idx));
    char copy[CORNE_LCD_LABEL_BYTES]={0};
    if(label)for(unsigned i=0;i<sizeof(copy)-1&&label[i];i++)copy[i]=label[i];
    k_spinlock_key_t key=k_spin_lock(&state_lock);
    state.layer=idx;memcpy(state.layer_name,copy,sizeof copy);
    k_spin_unlock(&state_lock,key);
}
static void sample_wpm(void){
    uint8_t wpm=(uint8_t)zmk_wpm_get_state(); /* stock status widget uses uint8_t */
    k_spinlock_key_t key=k_spin_lock(&state_lock);
    memmove(state.wpm,state.wpm+1,9);state.wpm[9]=wpm;
    k_spin_unlock(&state_lock,key);
}
#endif
static void render_work(struct k_work *work){
    ARG_UNUSED(work);
    if(!zmk_display_is_initialized())return;
    k_spinlock_key_t key=k_spin_lock(&state_lock);
    struct corne_lcd_state copy=state;
    k_spin_unlock(&state_lock,key);
    bool invert=IS_ENABLED(CONFIG_NICE_VIEW_WIDGET_INVERTED);
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    corne_lcd_render_left(frame,&copy,invert);
#else
    corne_lcd_render_right(frame,&copy,right_art,invert);
#endif
    unsigned first,count;
    if(!corne_lcd_dirty_rows(frame,last_frame,last_valid,&first,&count))return;
    struct display_buffer_descriptor desc={
        .buf_size=count*CORNE_LCD_STRIDE,.width=CORNE_LCD_WIDTH,
        .height=count,.pitch=CORNE_LCD_WIDTH,
    };
    int rc=display_write(panel,0,first,&desc,frame+first*CORNE_LCD_STRIDE);
    if(rc==0){memcpy(last_frame,frame,sizeof frame);last_valid=true;}
    else{
        /* A failed partial write may have changed some rows. The next event
         * retries the entire frame. Never affect keyboard/BT initialization. */
        last_valid=false;LOG_WRN("nice_view write failed: %d",rc);
    }
}
K_WORK_DEFINE(screen_update,render_work);
static void init_work(struct k_work *work){
    ARG_UNUSED(work);
    if(!device_is_ready(panel)){LOG_ERR("nice_view driver not ready");return;}
    struct display_capabilities caps;
    display_get_capabilities(panel,&caps);
    if(caps.x_resolution!=CORNE_LCD_WIDTH||caps.y_resolution!=CORNE_LCD_HEIGHT||
       caps.current_pixel_format!=PIXEL_FORMAT_MONO01||
       (caps.screen_info&(SCREEN_INFO_MONO_VTILED|SCREEN_INFO_MONO_MSB_FIRST))){
        LOG_ERR("Unsupported nice_view buffer format");return;
    }
    int rc=display_blanking_off(panel);
    if(rc&&rc!=-ENOTSUP){LOG_WRN("nice_view unblank failed: %d",rc);return;}
    sample_battery();sample_link();
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    sample_layer();sample_wpm();
#else
    right_art=(sys_rand32_get()&1u)?corne_art_balloon:corne_art_mountain;
#endif
    atomic_set(&ready,1);
    render_work(NULL);
}
K_WORK_DEFINE(screen_init,init_work);
int zmk_display_init(void){
    /* Called at the original ZMK location, after settings_load. */
    k_work_queue_start(&screen_q,screen_stack,K_THREAD_STACK_SIZEOF(screen_stack),5,NULL);
    k_work_submit_to_queue(&screen_q,&screen_init);
    return 0;
}
static int screen_event(const zmk_event_t *eh){
    if(!zmk_display_is_initialized())return ZMK_EV_EVENT_BUBBLE;
    bool changed=false;
    if(as_zmk_battery_state_changed(eh)){sample_battery();changed=true;}
#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
    if(as_zmk_usb_conn_state_changed(eh)){sample_battery();sample_link();changed=true;}
#endif
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    if(as_zmk_endpoint_changed(eh)||as_zmk_ble_active_profile_changed(eh)){
        sample_link();changed=true;
    }
    if(as_zmk_layer_state_changed(eh)){sample_layer();changed=true;}
    if(as_zmk_wpm_state_changed(eh)){sample_wpm();changed=true;}
#else
    if(as_zmk_split_peripheral_status_changed(eh)){sample_link();changed=true;}
#endif
    if(changed)k_work_submit_to_queue(&screen_q,&screen_update);
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(corne_direct_display,screen_event);
ZMK_SUBSCRIPTION(corne_direct_display,zmk_battery_state_changed);
#if IS_ENABLED(CONFIG_USB_DEVICE_STACK)
ZMK_SUBSCRIPTION(corne_direct_display,zmk_usb_conn_state_changed);
#endif
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
ZMK_SUBSCRIPTION(corne_direct_display,zmk_endpoint_changed);
ZMK_SUBSCRIPTION(corne_direct_display,zmk_ble_active_profile_changed);
ZMK_SUBSCRIPTION(corne_direct_display,zmk_layer_state_changed);
ZMK_SUBSCRIPTION(corne_direct_display,zmk_wpm_state_changed);
#else
ZMK_SUBSCRIPTION(corne_direct_display,zmk_split_peripheral_status_changed);
#endif
