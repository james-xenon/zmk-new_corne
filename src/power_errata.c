/*
 * SPDX-License-Identifier: MIT
 * CORNE_NRF52840_ERRATA_246_V3
 *
 * Nordic nRF52840 erratum 246: intermittent extra System ON idle current.
 * https://docs.nordicsemi.com/r/bundle/errata_nrf52840_rev3/page/err/nrf52840/rev3/latest/anomaly_840_246.html
 * Use the pinned nrfx silicon predicate on both halves (CORNE_ERRATA_SHARED_V14).
 * Nordic documents up to 40 uA extra while the 16 MHz clock is in use.
 */
#include <stdint.h>
#include <zephyr/init.h>
#include <nrfx.h>
#include <nrf52_erratas.h>

#if (!defined(CONFIG_SHIELD_EYELASH_CORNE_LEFT) && !defined(CONFIG_SHIELD_EYELASH_CORNE_RIGHT)) || \
    !defined(CONFIG_SOC_NRF52840) || !defined(CONFIG_ZMK_SPLIT)
#error "The Corne errata 246 source is only intended for the Eyelash Corne split"
#endif

static int corne_power_errata_init(void) {
#if NRF52_ERRATA_246_ENABLE_WORKAROUND
    if (nrf52_errata_246()) {
        *(volatile uint32_t *)0x4007AC84ul = 0x00000002ul;
    }
#endif
    return 0;
}

SYS_INIT(corne_power_errata_init, PRE_KERNEL_1, 0);
