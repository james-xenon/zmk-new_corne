#define DT_DRV_COMPAT zmk_behavior_ws2812_activity_sync

#include <zephyr/device.h>
#include <zephyr/sys/util.h>

#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk/corne_v18_limits.h>

#include <zmk_ws2812_widget/widget.h>

/* CORNE_REMOTE_ACTIVITY_V8: only actual existing activity heartbeats. */
#if IS_ENABLED(CONFIG_ZMK_SPLIT) && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
bool corne_activity_note_remote(void);
bool corne_activity_remote_allowed(void);
void corne_right_apply_layer_snapshot(uint32_t mask);
int corne_right_rgb_preference(bool on);
bool corne_right_accept_snapshot(uint32_t value, bool rgb);
bool corne_right_rgb_snapshot_is_new(uint32_t value);
#endif


static int behavior_ws2812_activity_sync_init(const struct device *dev)
{
    return 0;
}


/* GLOBAL split display synchronization.
 * param1 = 0 wakes the WS2812 display; param1 = 1 blanks it for idle.
 * GLOBAL locality executes the command on central and every peripheral. */
static int on_keymap_binding_pressed(
    struct zmk_behavior_binding *binding,
    struct zmk_behavior_binding_event event)
{
    ARG_UNUSED(event);
    if (binding->param1 & CORNE_V18_SYNC_TAG) {
#if IS_ENABLED(CONFIG_ZMK_SPLIT) && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
        if (corne_activity_remote_allowed()) {
            (void)corne_v18_receive_limits(binding->param1,binding->param2);
        }
#endif
        return ZMK_BEHAVIOR_OPAQUE;
    }

    /* param1 = 0 is an activity heartbeat: wake this half and reset its local
     * idle timer.  param1 = 1 is kept as a compatibility path for an explicit
     * local blank request, although the fixed idle design no longer depends on
     * central-to-peripheral OFF delivery. */
    /* CORNE_REMOTE_ACTIVITY_V9: snapshot-only messages do not create activity. */
#if IS_ENABLED(CONFIG_ZMK_SPLIT) && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    /* CORNE_SLEEP_ACTIVITY_GATE_V11: a delayed activity message must not
     * apply its RGB/layer state while a manual sleep rejects that activity. */
    if ((binding->param1 == 0 || binding->param1 == 2) &&
        !corne_activity_remote_allowed()) {
        return ZMK_BEHAVIOR_OPAQUE;
    }
    if ((binding->param1 == 0 || binding->param1 == 2) &&
        (binding->param2 & 0xFF000000U) == 0xC9000000U) {
        if (corne_right_accept_snapshot(binding->param2, false)) {
            corne_right_apply_layer_snapshot(binding->param2 & 0x00000084U);
        }
        /* A missed RGB_OFF must not leave a stale ON preference. No change
         * to brightness, hue, effect or saved-settings layout. */
        if ((binding->param2 & BIT(9)) && corne_right_rgb_snapshot_is_new(binding->param2)) {
            int rc = corne_right_rgb_preference((binding->param2 & BIT(8)) != 0);
            if (rc == 0) {
                (void)corne_right_accept_snapshot(binding->param2, true);
            }
        }
    }
#endif
    if (binding->param1 == 0) {
#if IS_ENABLED(CONFIG_ZMK_SPLIT) && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
        if (!corne_activity_note_remote()) {
            return ZMK_BEHAVIOR_OPAQUE;
        }
#endif
        ws2812_note_activity();
    } else if (binding->param1 == 1) {
        ws2812_apply_idle_sync(true);
    }

    return ZMK_BEHAVIOR_OPAQUE;
}


static int on_keymap_binding_released(
    struct zmk_behavior_binding *binding,
    struct zmk_behavior_binding_event event)
{
    ARG_UNUSED(binding);
    ARG_UNUSED(event);
    return ZMK_BEHAVIOR_OPAQUE;
}


static const struct behavior_driver_api behavior_ws2812_activity_sync_driver_api = {
    .locality = BEHAVIOR_LOCALITY_GLOBAL,

    .binding_pressed = on_keymap_binding_pressed,
    .binding_released = on_keymap_binding_released,

#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .get_parameter_metadata = zmk_behavior_get_empty_param_metadata,
#endif
};


#define WS2812_ACTIVITY_SYNC_INST(n) \
    BEHAVIOR_DT_INST_DEFINE(n, \
                            behavior_ws2812_activity_sync_init, \
                            NULL, \
                            NULL, \
                            NULL, \
                            POST_KERNEL, \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, \
                            &behavior_ws2812_activity_sync_driver_api);


DT_INST_FOREACH_STATUS_OKAY(WS2812_ACTIVITY_SYNC_INST)