static bool sleep_still_due(bool manual, atomic_val_t epoch, atomic_val_t sequence) {
    if (is_usb_power_present() || atomic_get(&corne_limits_writing) || atomic_get(&activity_epoch) != epoch ||
        zmk_activity_get_state() != ZMK_ACTIVITY_SLEEP) {
        return false;
    }
    if (manual) {
        return atomic_get(&manual_pending) && atomic_get(&manual_sequence) == sequence;
    }
    return !atomic_get(&manual_pending) && corne_v18_sleep_due(corne_v18_get_limits(),inactive_ms());
}

static void recover_aborted_sleep(void) {
    atomic_set(&sleep_transition, 0);
    /* Re-emit ACTIVE after PM resume even if an event arrived during sleep.
     * It can restart ADC/RGB which were deliberately blocked in transition. */
    (void)set_state(ZMK_ACTIVITY_IDLE);
    if (!corne_v18_idle_due(corne_v18_get_limits(),inactive_ms())) {
        (void)set_state(ZMK_ACTIVITY_ACTIVE);
    }
}

static void defer_sleep(bool manual, atomic_val_t epoch, atomic_val_t sequence,
                        enum corne_sleep_stage stage, int error) {
    corne_sleep_evidence.stage = stage;
    corne_sleep_evidence.error = error;
    unsigned int key = irq_lock();
    if (manual && atomic_get(&manual_sequence) == sequence &&
        atomic_get(&activity_epoch) == epoch && atomic_get(&manual_pending) &&
        (manual_attempts >= MANUAL_MAX_ATTEMPTS || is_usb_power_present())) {
        atomic_set(&manual_pending, 0);
    }
    irq_unlock(key);
    /* Fixed common retry policy, no role-specific exponential backoff.
     * A fresh activity epoch or manual request resets the deadline. */
    bool matrix_busy = error == -EBUSY &&
                       (stage == CORNE_SLEEP_MATRIX || stage == CORNE_SLEEP_FINAL);
    retry_after = k_uptime_get() + ((manual || matrix_busy) ? RETRY_BUSY_MS : RETRY_FAULT_MS);
}

void activity_work_handler(struct k_work *work) {
    ARG_UNUSED(work);
    unsigned int key = irq_lock();
    atomic_val_t epoch = atomic_get(&activity_epoch);
    atomic_val_t sequence = atomic_get(&manual_sequence);
    bool usb = is_usb_power_present();
    if (usb) {
        atomic_set(&manual_pending, 0);
    }
    bool manual = atomic_get(&manual_pending) != 0;
    uint32_t inactivity = inactive_ms();
    struct corne_v18_limits limits=corne_limits;
    bool limits_writing=atomic_get(&corne_limits_writing)!=0;
    irq_unlock(key);
    if (limits_writing) return;

    if (retry_epoch != epoch || retry_sequence != sequence) {
        retry_epoch = epoch;
        retry_sequence = sequence;
        retry_after = 0;
        manual_attempts = 0;
        settings_failures = 0;
    }

    if (!usb && (manual || corne_v18_sleep_due(limits,inactivity)) && k_uptime_get() >= retry_after) {
        if (manual) {
            ++manual_attempts;
        }
        ++corne_sleep_evidence.attempts;
        corne_sleep_evidence.manual = manual;
        corne_sleep_evidence.error = 0;
        corne_sleep_evidence.settings_error = 0;
        corne_sleep_evidence.stage = CORNE_SLEEP_MATRIX;
        int rc = corne_kscan_sleep_idle(kscan);
        if (rc != 0) {
            defer_sleep(manual, epoch, sequence, CORNE_SLEEP_MATRIX, rc);
            return;
        }

        atomic_set(&sleep_transition, 1);
        enum corne_sleep_stage stage = CORNE_SLEEP_EVENT;
        corne_sleep_evidence.stage = stage;
        bool pm_attempted = false;
        rc = set_state(ZMK_ACTIVITY_SLEEP);
        if (rc < 0) {
            goto abort;
        }
        if (!sleep_still_due(manual, epoch, sequence)) {
            stage = CORNE_SLEEP_CANCELLED;
            rc = -ECANCELED;
            goto abort;
        }

        /* CORNE_SLEEP_SETTINGS_V15: flush changed RGB preferences before
         * suspending flash. The transition blocks new preference mutations
         * until recovery. Persistent storage faults have a bounded policy. */
        stage = CORNE_SLEEP_SETTINGS;
        corne_sleep_evidence.stage = stage;
        rc = corne_rgb_flush_settings();
        int widget_rc = corne_widget_flush_settings();
        if (rc == 0) {
            rc = widget_rc;
        }
        if (rc != 0) {
            corne_sleep_evidence.settings_error = rc;
            ++settings_failures;
            /* A persistent flash fault must not keep an unattended keyboard
             * awake forever. Manual OFF refuses to discard unsaved changes;
             * automatic OFF permits the last persisted state after 3 tries. */
            if (manual || settings_failures < AUTO_SETTINGS_MAX_ATTEMPTS) {
                goto abort;
            }
            LOG_WRN("RGB settings not saved before automatic OFF: %d", rc);
        } else {
            settings_failures = 0;
        }
        if (!sleep_still_due(manual, epoch, sequence)) {
            stage = CORNE_SLEEP_CANCELLED;
            rc = -ECANCELED;
            goto abort;
        }

        stage = CORNE_SLEEP_WAKE;
        corne_sleep_evidence.stage = stage;
        if (!device_is_ready(kscan) || (!pm_device_wakeup_is_enabled(kscan) &&
                                       !pm_device_wakeup_enable(kscan, true))) {
            rc = -EIO;
            goto abort;
        }
        stage = CORNE_SLEEP_PM;
        corne_sleep_evidence.stage = stage;
#if defined(CONFIG_CORNE_DIRECT_DISPLAY) && defined(CONFIG_ZMK_DISPLAY)
        /* V39.2: finish any synchronous display transfer before system PM.
         * sleep_transition prevents queued display work from reopening SPI0. */
        extern int corne_direct_display_prepare_sleep(void);
        rc = corne_direct_display_prepare_sleep();
        if (rc != 0) {
            goto abort;
        }
        if (!sleep_still_due(manual, epoch, sequence)) {
            stage = CORNE_SLEEP_CANCELLED;
            rc = -ECANCELED;
            goto abort;
        }
#endif
        pm_attempted = true;
        rc = zmk_pm_suspend_devices();
        if (rc < 0) {
            goto abort;
        }

        /* Same final hardware wake guard on both shields. The matrix and
         * activity handlers share the system queue. Lock only for the final
         * GPIO re-arm and OFF boundary, not for suspend or event handlers. */
        key = irq_lock();
        stage = CORNE_SLEEP_FINAL;
        corne_sleep_evidence.stage = stage;
        rc = corne_kscan_prepare_system_off(kscan);
        if (rc == 0 && !sleep_still_due(manual, epoch, sequence)) {
            stage = CORNE_SLEEP_CANCELLED;
            rc = -ECANCELED;
        }
        /* Read actual output latch and peripheral ENABLE, not software
         * RGB preference. Diagnostic only: no new hardware-error gate. */
        corne_sleep_evidence.rail_out = (NRF_P0->OUT >> 13) & 1U;
        corne_sleep_evidence.rail_dir = (NRF_P0->DIR >> 13) & 1U;
        corne_sleep_evidence.spim3_enable = NRF_SPIM3->ENABLE;
        if (rc == 0) {
            corne_sleep_evidence.stage = CORNE_SLEEP_OFF;
            corne_sleep_evidence.error = 0;
            sys_poweroff();
            /* sys_poweroff should not return. Recover if a platform stub does. */
            rc = -EIO;
        }
        irq_unlock(key);
    abort:
        if (pm_attempted) {
            zmk_pm_resume_devices();
        }
        recover_aborted_sleep();
        defer_sleep(manual, epoch, sequence, stage, rc);
        return;
    }
    if (corne_v18_idle_due(limits,inactivity) &&
        corne_v18_idle_due(corne_v18_get_limits(),inactive_ms())) {
        (void)set_state(ZMK_ACTIVITY_IDLE);
        if (!corne_v18_idle_due(corne_v18_get_limits(),inactive_ms())) {
            (void)set_state(ZMK_ACTIVITY_ACTIVE);
        }
    } else if (zmk_activity_get_state()==ZMK_ACTIVITY_IDLE &&
               !corne_v18_idle_due(corne_v18_get_limits(),inactive_ms())) {
        (void)set_state(ZMK_ACTIVITY_ACTIVE);
    }
}
K_WORK_DEFINE(activity_work, activity_work_handler);

/* Both behavior entry points enqueue the same worker; never power off
 * from a GATT callback, key event, or the central split delivery worker. */
