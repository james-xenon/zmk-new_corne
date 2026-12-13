/* SPDX-License-Identifier: MIT
 * Session control shared by the firmware monitor and host tests.
 * Time is monotonic milliseconds; no wall clock and no persistent logging.
 */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#define CORNE_MONITOR_OFF 0u
#define CORNE_MONITOR_SESSION 1u
#define CORNE_MONITOR_CONTINUOUS 2u
#define CORNE_SESSION_LEASE_MS 15000
struct corne_monitor_policy {
    unsigned mode;
    int64_t until_ms;
};
static inline bool corne_monitor_set(struct corne_monitor_policy *p,unsigned mode,int64_t now) {
    if (mode>CORNE_MONITOR_CONTINUOUS) return false;
    p->mode=mode;
    p->until_ms=mode==CORNE_MONITOR_SESSION?now+CORNE_SESSION_LEASE_MS:0;
    return true;
}
static inline bool corne_monitor_requested(struct corne_monitor_policy *p,int64_t now) {
    if (p->mode==CORNE_MONITOR_SESSION && now>=p->until_ms) {
        p->mode=CORNE_MONITOR_OFF; p->until_ms=0;
    }
    return p->mode!=CORNE_MONITOR_OFF;
}
static inline bool corne_monitor_should_run(struct corne_monitor_policy *p,int64_t now,
                                             bool active,bool sleeping) {
    return corne_monitor_requested(p,now) && active && !sleeping;
}
