/* SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>
#include <zephyr/logging/log.h>
#include <zmk/ble.h>
#include <zmk/studio/custom.h>
#include <pb_decode.h>
#include <pb_encode.h>
#include <proto/zmk/device_info/device_info.pb.h>
#include "corne_build_version.h"
LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);
static struct zmk_rpc_custom_subsystem_meta meta={
    .ui_urls=NULL,.ui_urls_count=0,.security=ZMK_STUDIO_RPC_HANDLER_UNSECURED};
ZMK_RPC_CUSTOM_SUBSYSTEM(zmk__device_info,&meta,handle_info);
ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER(zmk__device_info,zmk_device_info_Response);
#define COPY_STR(dst,src) snprintf((dst),sizeof(dst),"%s",(src))
static bool handle_info(const zmk_custom_CallRequest *raw,pb_callback_t *encode) {
    zmk_device_info_Response *res=ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER_ALLOCATE(zmk__device_info,encode);
    zmk_device_info_Request req=zmk_device_info_Request_init_zero;
    pb_istream_t in=pb_istream_from_buffer(raw->payload.bytes,raw->payload.size);
    if (!pb_decode(&in,zmk_device_info_Request_fields,&req) ||
        req.which_request_type!=zmk_device_info_Request_get_device_info_tag) {
        res->which_response_type=zmk_device_info_Response_error_tag;
        COPY_STR(res->response_type.error.message,"Unsupported device info request"); return true;
    }
    res->which_response_type=zmk_device_info_Response_device_info_tag;
    zmk_device_info_DeviceInfoResponse *info=&res->response_type.device_info;
    info->has_build=true;info->has_hardware=true;info->has_zmk_config=true;info->has_runtime=true;
    COPY_STR(info->build.zmk_version,"0.3.0");
    info->build.zmk_dirty=true;
    COPY_STR(info->build.zmk_config_version,CORNE_CONFIG_VERSION);
    COPY_STR(info->build.module_version,CORNE_MODULE_VERSION);
    COPY_STR(info->build.zephyr_version,"3.5.0");
    COPY_STR(info->build.board,CONFIG_BOARD);
    /* Known physical nRF52840 capacity, not free heap or app partition size.
     * Leave reset reason and unique device ID unset; don't fake diagnostics. */
    info->hardware.flash_size_kb=1024;
    info->hardware.sram_size_kb=256;
    COPY_STR(info->zmk_config.kscan_compatible,"zmk,kscan-gpio-matrix");
    info->zmk_config.ble_enabled=IS_ENABLED(CONFIG_ZMK_BLE);
    info->zmk_config.ble_profile_count=ZMK_BLE_PROFILE_COUNT;
    info->zmk_config.usb_enabled=IS_ENABLED(CONFIG_ZMK_USB);
    info->zmk_config.split_enabled=IS_ENABLED(CONFIG_ZMK_SPLIT);
    COPY_STR(info->zmk_config.split_role,"central");
    info->zmk_config.display_enabled=IS_ENABLED(CONFIG_ZMK_DISPLAY);
    info->zmk_config.rgb_underglow_enabled=IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW);
    info->zmk_config.backlight_enabled=IS_ENABLED(CONFIG_ZMK_BACKLIGHT);
    info->zmk_config.battery_level_enabled=IS_ENABLED(CONFIG_ZMK_BATTERY_REPORTING);
    info->runtime.uptime_ms=k_uptime_get_32();
    return true;
}
