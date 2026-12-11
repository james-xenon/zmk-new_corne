#define DT_DRV_COMPAT zmk_behavior_sleep_all

#include <zephyr/device.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>
#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#include <drivers/behavior.h>
#include <zmk/behavior.h>
#if !IS_ENABLED(CONFIG_ZMK_SPLIT) || IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#include <zmk/endpoints.h>
#endif

void corne_activity_request_sleep(void);
bool is_usb_power_present(void);
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_LEFT)
#include <zmk/event_manager.h>
#include <zmk/events/position_state_changed.h>
#endif

#if IS_ENABLED(CONFIG_ZMK_SPLIT) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#include <zmk/split/central.h>
#endif

#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_LEFT)
BUILD_ASSERT(ZMK_SPLIT_CENTRAL_PERIPHERAL_COUNT == 1, "Corne has one right half");
bool corne_split_sleep_begin(uint32_t ticket);
int corne_split_sleep_status(uint32_t ticket);
void corne_split_sleep_cancel(uint32_t ticket);
bool corne_split_sleep_peer_absent(void);
static atomic_t central_sleep_busy;
static atomic_t central_sleep_cancelled;
static bool central_sleep_wait_link;
static atomic_t central_sleep_sequence;
static uint32_t central_sleep_ticket;
static int64_t central_sleep_deadline;
#endif

/* CORNE_SLEEP_ALL_V10 / CORNE_SLEEP_ALL_V11:
 * After local BLE transmit acceptance, wait for actual link loss (bounded).
 * This covers the right's three attempts and the supervision timeout without
 * confusing local enqueue success with peer execution or System OFF.
 * No normal-mode polling, new packet type, or new BLE characteristic. */
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_LEFT)
#define CORNE_SLEEP_LINK_TIMEOUT_MS 12000
static void central_sleep_abort(void) {
    if (central_sleep_ticket != 0) {
        corne_split_sleep_cancel(central_sleep_ticket);
        central_sleep_ticket = 0;
    }
    central_sleep_wait_link = false;
    atomic_set(&central_sleep_busy, 0);
}

/* A fresh key press, not the release that initiated sleep or releases
 * generated on disconnect, cancels the central side of this request. */
static int corne_sleep_cancel_listener(const zmk_event_t *eh) {
    const struct zmk_position_state_changed *ev = as_zmk_position_state_changed(eh);
    if (ev && ev->state && atomic_get(&central_sleep_busy)) {
        atomic_set(&central_sleep_cancelled, 1);
    }
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(corne_sleep_cancel, corne_sleep_cancel_listener);
ZMK_SUBSCRIPTION(corne_sleep_cancel, zmk_position_state_changed);
#endif
static void central_sleep_work_handler(struct k_work *work);
K_WORK_DELAYABLE_DEFINE(central_sleep_work, central_sleep_work_handler);

static void central_sleep_work_handler(struct k_work *work) {
    (void)work;
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_LEFT)
    if (atomic_get(&central_sleep_cancelled) || is_usb_power_present()) {
        central_sleep_abort();
        return;
    }
    if (central_sleep_ticket != 0) {
        int status = corne_split_sleep_status(central_sleep_ticket);
        if (status == 0 && k_uptime_get() < central_sleep_deadline) {
            (void)k_work_reschedule(&central_sleep_work, K_MSEC(100));
            return;
        }
        if (status != 1) {
            central_sleep_abort();
            return;
        }
        central_sleep_ticket = 0;
        central_sleep_wait_link = true;
        central_sleep_deadline = k_uptime_get() + CORNE_SLEEP_LINK_TIMEOUT_MS;
    }
    if (central_sleep_wait_link && !corne_split_sleep_peer_absent()) {
        if (k_uptime_get() >= central_sleep_deadline) {
            central_sleep_abort();
            return;
        }
        (void)k_work_reschedule(&central_sleep_work, K_MSEC(250));
        return;
    }
    if (!corne_split_sleep_peer_absent() || atomic_get(&central_sleep_cancelled)) {
        central_sleep_abort();
        return;
    }
    central_sleep_wait_link = false;
#endif

    /* CORNE_SLEEP_ALL_V13: keep the central HID-release behavior from
     * ZMK soft-off, but use the same activity/PM path as automatic sleep.
     * The 100 ms wait already existed in upstream zmk_pm_soft_off(). */
#if !IS_ENABLED(CONFIG_ZMK_SPLIT) || IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    zmk_endpoints_clear_current();
    k_sleep(K_MSEC(100));
#endif
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_LEFT)
    if (atomic_get(&central_sleep_cancelled) || is_usb_power_present() ||
        !corne_split_sleep_peer_absent()) {
        central_sleep_abort();
        return;
    }
#endif
    corne_activity_request_sleep();
#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_LEFT)
    atomic_set(&central_sleep_busy, 0);
#endif
}

static int on_sleep_all_pressed(struct zmk_behavior_binding *binding,
                                struct zmk_behavior_binding_event event) {
    (void)binding;
    (void)event;
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_sleep_all_released(struct zmk_behavior_binding *binding,
                                 struct zmk_behavior_binding_event event) {
    (void)binding;
    if (is_usb_power_present()) {
        return ZMK_BEHAVIOR_OPAQUE;
    }

#if IS_ENABLED(CONFIG_SHIELD_EYELASH_CORNE_LEFT)
    if (!atomic_cas(&central_sleep_busy, 0, 1)) {
        return ZMK_BEHAVIOR_OPAQUE;
    }
    atomic_set(&central_sleep_cancelled, 0);
    central_sleep_wait_link = false;
    uint32_t ticket;
    do {
        ticket = ((uint32_t)atomic_inc(&central_sleep_sequence) + 1U) & 0x1FFFFFFFU;
    } while (ticket == 0);
    if (corne_split_sleep_begin(ticket)) {
        struct zmk_behavior_binding peripheral_sleep = {
            .behavior_dev = "slpsrc",
            .param1 = 0,
            .param2 = ticket,
        };
        central_sleep_ticket = ticket;
        central_sleep_deadline = k_uptime_get() + 2000;
        int rc = zmk_split_central_invoke_behavior(0, &peripheral_sleep, event, false);
        if (rc != 0) {
            central_sleep_abort();
            return ZMK_BEHAVIOR_OPAQUE;
        }
        (void)k_work_reschedule(&central_sleep_work, K_MSEC(100));
        return ZMK_BEHAVIOR_OPAQUE;
    }
    central_sleep_ticket = 0;
    if (!corne_split_sleep_peer_absent()) {
        /* Still negotiating the link, not known to be absent. */
        central_sleep_abort();
        return ZMK_BEHAVIOR_OPAQUE;
    }
#elif IS_ENABLED(CONFIG_ZMK_SPLIT) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    struct zmk_behavior_binding peripheral_sleep = {
        .behavior_dev = "slpsrc", .param1 = 0, .param2 = 0,
    };
    for (uint8_t source = 0; source < ZMK_SPLIT_CENTRAL_PERIPHERAL_COUNT; source++) {
        (void)zmk_split_central_invoke_behavior(source, &peripheral_sleep, event, false);
    }
#endif

    (void)k_work_reschedule(&central_sleep_work, K_MSEC(750));

    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api behavior_sleep_all_driver_api = {
    .locality = BEHAVIOR_LOCALITY_CENTRAL,
    .binding_pressed = on_sleep_all_pressed,
    .binding_released = on_sleep_all_released,
};

BEHAVIOR_DT_INST_DEFINE(0, NULL, NULL, NULL, NULL,
                        POST_KERNEL,
                        CONFIG_KERNEL_INIT_PRIORITY_DEFAULT,
                        &behavior_sleep_all_driver_api);
