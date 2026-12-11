void corne_activity_request_sleep(void);
void corne_activity_request_sleep(void) {
    unsigned int key = irq_lock();
    if (is_usb_power_present() || atomic_get(&sleep_transition) || atomic_get(&manual_pending)) {
        irq_unlock(key);
        return;
    }
    atomic_inc(&manual_sequence);
    atomic_set(&manual_pending, 1);
    irq_unlock(key);
    (void)k_work_submit(&activity_work);
}
void activity_expiry_function(struct k_timer *_timer) {
    ARG_UNUSED(_timer);
    (void)k_work_submit(&activity_work);
}
K_TIMER_DEFINE(activity_timer, activity_expiry_function, NULL);
static int activity_init(void) {
    atomic_set(&activity_last_uptime, (atomic_val_t)k_uptime_get_32());
    k_timer_start(&activity_timer, K_SECONDS(1), K_SECONDS(1));
    return 0;
}
ZMK_LISTENER(activity, activity_event_listener);
ZMK_SUBSCRIPTION(activity, zmk_position_state_changed);
ZMK_SUBSCRIPTION(activity, zmk_sensor_event);
#if IS_ENABLED(CONFIG_ZMK_POINTING)
static void note_activity_work_cb(struct k_work *_work) {
    ARG_UNUSED(_work);
    (void)note_activity();
}
K_WORK_DEFINE(note_activity_work, note_activity_work_cb);
static void activity_input_listener(struct input_event *ev) {
    ARG_UNUSED(ev);
    (void)k_work_submit(&note_activity_work);
}
INPUT_CALLBACK_DEFINE(NULL, activity_input_listener);
#endif
SYS_INIT(activity_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
