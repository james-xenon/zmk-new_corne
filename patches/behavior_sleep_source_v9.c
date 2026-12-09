#define DT_DRV_COMPAT zmk_behavior_sleep_source

#include <zephyr/device.h>
#include <zephyr/init.h>
#include <zephyr/sys/poweroff.h>

#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk/pm.h>

/* CORNE_MANUAL_SLEEP_V9 */
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT) && IS_ENABLED(CONFIG_ZMK_SLEEP)
void corne_activity_request_sleep(void);
#endif

static int on_sleep_pressed(struct zmk_behavior_binding *binding,
                            struct zmk_behavior_binding_event event) {
    /* Ждём release, чтобы central успел получить отпускание клавиши. */
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_sleep_released(struct zmk_behavior_binding *binding,
                             struct zmk_behavior_binding_event event) {

#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_RIGHT) && IS_ENABLED(CONFIG_ZMK_SLEEP)
    corne_activity_request_sleep();
#else
    if (zmk_pm_suspend_devices() < 0) {
        zmk_pm_resume_devices();
        return ZMK_BEHAVIOR_OPAQUE;
    }

    sys_poweroff();
#endif

    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api behavior_sleep_source_driver_api = {
    .locality = BEHAVIOR_LOCALITY_EVENT_SOURCE,
    .binding_pressed = on_sleep_pressed,
    .binding_released = on_sleep_released,
};

BEHAVIOR_DT_INST_DEFINE(0, NULL, NULL, NULL, NULL,
                        POST_KERNEL,
                        CONFIG_KERNEL_INIT_PRIORITY_DEFAULT,
                        &behavior_sleep_source_driver_api);