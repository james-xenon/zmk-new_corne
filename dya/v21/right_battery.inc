/* SPDX-License-Identifier: MIT -- included in existing split BLE central.c.
 * Cache only genuine BAS reads/notifications, never disconnect's synthetic 0.
 * No new BLE traffic. The cache is invalidated before slot reuse. */
#include <zephyr/kernel.h>
static struct k_spinlock corne_bat_lock;
static bool corne_bat_valid;
static uint8_t corne_bat_percent;
static uint32_t corne_bat_time;
static void corne_bat_sample(unsigned source,uint8_t value) {
    if (source!=0 || value>100) return;
    k_spinlock_key_t k=k_spin_lock(&corne_bat_lock);
    corne_bat_valid=true; corne_bat_percent=value; corne_bat_time=k_uptime_get_32();
    k_spin_unlock(&corne_bat_lock,k);
}
static void corne_bat_clear(unsigned source) {
    if (source!=0) return;
    k_spinlock_key_t k=k_spin_lock(&corne_bat_lock);
    corne_bat_valid=false;
    k_spin_unlock(&corne_bat_lock,k);
}
int corne_v21_right_battery(uint32_t *age_ms) {
    k_spinlock_key_t k=k_spin_lock(&corne_bat_lock);
    int value=corne_bat_valid?corne_bat_percent:-1;
    *age_ms=corne_bat_valid?k_uptime_get_32()-corne_bat_time:UINT32_MAX;
    k_spin_unlock(&corne_bat_lock,k);
    return value;
}
