/* SPDX-License-Identifier: MIT
 * Included in the V15 activity implementation, not a second activity engine.
 * All changes are serialized with its existing IRQ/epoch/transition guard.
 */
static struct corne_v18_limits corne_limits = {
    CONFIG_ZMK_IDLE_TIMEOUT, CONFIG_ZMK_IDLE_SLEEP_TIMEOUT
};
static atomic_t corne_limits_writing;
struct corne_v18_limits corne_v18_get_limits(void) {
    unsigned int key=irq_lock();
    struct corne_v18_limits v=corne_limits;
    irq_unlock(key);
    return v;
}
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
static int corne_limits_load(const char *name,size_t len,settings_read_cb read_cb,void *arg) {
    if (strcmp(name,"pair")) return -ENOENT;
    struct corne_v18_limits v;
    if (len==sizeof(v) && read_cb(arg,&v,sizeof(v))==(ssize_t)sizeof(v) &&
        corne_v18_limits_valid(v)) {
        unsigned int key=irq_lock();
        corne_limits=v;
        irq_unlock(key);
    }
    return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(corne_activity_v18,"corne_activity_v18",NULL,
                               corne_limits_load,NULL,NULL);
#endif
int corne_v18_set_limits(struct corne_v18_limits v) {
    if (!corne_v18_limits_valid(v)) return -EINVAL;
    unsigned int key=irq_lock();
    if (atomic_get(&sleep_transition) || atomic_get(&manual_pending) ||
        atomic_get(&corne_limits_writing)) {
        irq_unlock(key); return -EBUSY;
    }
    if (corne_v18_limits_equal(v,corne_limits)) {
        irq_unlock(key); return 0;
    }
    atomic_set(&corne_limits_writing,1);
    /* Invalidate any automatic sleep attempt started before the write. */
    atomic_inc(&activity_epoch);
    irq_unlock(key);
    int rc=0;
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    rc=settings_save_one("corne_activity_v18/pair",&v,sizeof(v));
#endif
    key=irq_lock();
    if (!rc) corne_limits=v;
    atomic_inc(&activity_epoch);
    atomic_set(&corne_limits_writing,0);
    irq_unlock(key);
    return rc;
}
int corne_v18_receive_limits(uint32_t tagged_idle,uint32_t sleep) {
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    return -ENOTSUP;
#else
    if (!(tagged_idle&CORNE_V18_SYNC_TAG)) return -EINVAL;
    return corne_v18_set_limits((struct corne_v18_limits){
        tagged_idle&~CORNE_V18_SYNC_TAG,sleep});
#endif
}
