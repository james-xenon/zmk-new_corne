#!/usr/bin/env python3
"""Corne QDEC V2: hardware debounce and signed two-edge detents.

The board has 48 quadrature steps and 24 detents per rotation. Only two
confirmed signed edges make one 15-degree sensor event. Invalid double
transitions have no direction and never synthesize movement.
Keep the sample FIFO and the existing ZMK sensor notification FIFO.
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

DRIVER_REL = Path("drivers/sensor/qdec_nrfx/qdec_nrfx.c")
MARKER = "QDEC_SAMPLE_FIFO_PATCH_V2_DEBOUNCE"
LEGACY_MARKER = "QDEC_SAMPLE_FIFO_PATCH_V1_INVALID_RECOVERY"
# Keep the existing GitHub Actions verification substring without changing build.yml.
WORKFLOW_MARKER = "QDEC_SAMPLE_FIFO_PATCH_V1"
QUEUE_SIZE = 128


def fail(message: str) -> "NoReturn":
    raise SystemExit(f"QDEC sample FIFO patch: ERROR: {message}")


def replace_region(text: str, start_marker: str, end_marker: str, replacement: str) -> str:
    start = text.find(start_marker)
    end = text.find(end_marker, start + 1)
    if start < 0 or end < 0:
        fail(f"cannot locate source region: {start_marker!r} -> {end_marker!r}")
    return text[:start] + replacement + text[end:]


def verify(text: str) -> None:
    required = [
        MARKER,
        WORKFLOW_MARKER,
        "int8_t partial_steps;",
        "sample == 2",
        "data->partial_steps = 0;",
        "data->partial_steps += sample;",
        "data->partial_steps == 2 || data->partial_steps == -2",
        ".dbfen = true,",
        ".sampleper = NRF_QDEC_SAMPLEPER_1024US,",
        ".sample_inten = true,",
        ".reportper_inten = false,",
        "NRF_QDEC_SHORT_REPORTRDY_READCLRACC_MASK",
        "data->fetched_tick = data->tick_queue[data->tick_tail];",
        "BUILD_ASSERT(QDEC_PROP(idx, steps) == 48,",
    ]
    for item in required:
        if item not in text:
            fail(f"verification failed: missing {item!r}")

    # Both fields must remain inside the macro-defined initializer. Without the
    # backslash, GCC reports '.reportper_inten' as an unexpected top-level token.
    if not re.search(
        r"\.sample_inten\s*=\s*true,[ \t]*\\\r?\n[ \t]*\.reportper_inten\s*=\s*false,",
        text,
    ):
        fail("sample/report interrupt fields lack the required C macro continuation")
    if "last_direction" in text or "recovered_double_samples" in text:
        fail("obsolete direction guessing remains")
    if not re.search(r"\.dbfen\s*=\s*true,[ \t]*\\\r?\n", text):
        fail("debounce configuration lacks C macro continuation")
    if ".reportper_inten = true," in text:
        fail("aggregated report interrupt is still enabled")


def main() -> None:
    if len(sys.argv) != 2:
        fail("usage: python3 patch_qdec_sample_fifo.py /path/to/zephyr")

    zephyr = Path(sys.argv[1]).resolve()
    driver = zephyr / DRIVER_REL
    if not driver.is_file():
        fail(f"driver not found: {driver}")

    text = driver.read_text(encoding="utf-8")
    if MARKER in text:
        verify(text)
        print("QDEC V2 debounce patch already applied and verified.")
        return

    if LEGACY_MARKER in text:
        fail("V1 is already applied; restore qdec_nrfx.c from the pinned Zephyr revision first")

    if "static int qdec_nrfx_sample_fetch(" not in text or "static int qdec_nrfx_channel_get(" not in text:
        fail("unexpected qdec_nrfx.c structure; no changes made")
    if "case NRF_QDEC_EVENT_SAMPLERDY:" not in text or ".reportper_inten = true," not in text:
        fail("expected Zephyr v3.5.0+zmk-fixes QDEC code not found; no changes made")

    data_struct = f'''/* {MARKER}; {WORKFLOW_MARKER} workflow compatibility. */
#define QDEC_TICK_QUEUE_SIZE {QUEUE_SIZE}
struct qdec_nrfx_data {{
    int8_t tick_queue[QDEC_TICK_QUEUE_SIZE];
    uint16_t tick_head;
    uint16_t tick_tail;
    uint16_t tick_count;
    int32_t fetched_tick;
    int8_t partial_steps;
    uint32_t invalid_double_samples;
    uint32_t tick_queue_overflows;
    sensor_trigger_handler_t data_ready_handler;
    const struct sensor_trigger *data_ready_trigger;
}};

'''
    text = replace_region(text, "struct qdec_nrfx_data {", "struct qdec_nrfx_config {", data_struct)

    # The report accumulator path is deliberately replaced: it coalesces signed
    # movements across REPORTPER and can cancel a forward/backward pair.
    text = replace_region(text, "static void accumulate(", "static int qdec_nrfx_sample_fetch(", "")

    sample_fetch = '''static int qdec_nrfx_sample_fetch(const struct device *dev,
                                  enum sensor_channel chan)
{
    struct qdec_nrfx_data *data = dev->data;
    unsigned int key;

    if ((chan != SENSOR_CHAN_ALL) && (chan != SENSOR_CHAN_ROTATION)) {
        return -ENOTSUP;
    }

    key = irq_lock();
    if (data->tick_count == 0) {
        irq_unlock(key);
        return -EAGAIN;
    }

    data->fetched_tick = data->tick_queue[data->tick_tail];
    data->tick_tail = (data->tick_tail + 1) & (QDEC_TICK_QUEUE_SIZE - 1);
    data->tick_count--;
    irq_unlock(key);

    return 0;
}

'''
    text = replace_region(text, "static int qdec_nrfx_sample_fetch(", "static int qdec_nrfx_channel_get(", sample_fetch)

    channel_get = '''static int qdec_nrfx_channel_get(const struct device *dev,
                                 enum sensor_channel chan,
                                 struct sensor_value *val)
{
    const struct qdec_nrfx_config *config = dev->config;
    struct qdec_nrfx_data *data = dev->data;
    int32_t tick = data->fetched_tick;

    if (chan != SENSOR_CHAN_ROTATION) {
        return -ENOTSUP;
    }

    val->val1 = (tick * FULL_ANGLE) / config->steps;
    val->val2 = (tick * FULL_ANGLE) - (val->val1 * config->steps);
    if (val->val2 != 0) {
        val->val2 *= 1000000;
        val->val2 /= config->steps;
    }

    return 0;
}

'''
    text = replace_region(text, "static int qdec_nrfx_channel_get(", "static int qdec_nrfx_trigger_set(", channel_get)

    event_handler = '''/* Called in the QDEC ISR with interrupts locked. */
static int8_t qdec_nrfx_decode_sample(struct qdec_nrfx_data *data, int8_t sample)
{
    if (sample == 2) {
        /* A double transition has unknown direction. Discard the ambiguous
         * sample and the unfinished detent rather than inventing a click. */
        data->invalid_double_samples++;
        data->partial_steps = 0;
        return 0;
    }
    if (sample != 1 && sample != -1) {
        return 0;
    }

    /* Opposing half-detent motion cancels before reaching the ZMK queue. */
    data->partial_steps += sample;
    if (data->partial_steps == 2 || data->partial_steps == -2) {
        int8_t tick = data->partial_steps;
        data->partial_steps = 0;
        return tick;
    }
    return 0;
}

static void qdec_nrfx_event_handler(nrfx_qdec_event_t event, void *p_context)
{
    const struct device *dev = p_context;
    struct qdec_nrfx_data *data = dev->data;
    sensor_trigger_handler_t handler;
    const struct sensor_trigger *trig;
    unsigned int key;
    int8_t tick;

    if (event.type != NRF_QDEC_EVENT_SAMPLERDY || event.data.sample.value == 0) {
        return;
    }

    key = irq_lock();
    handler = data->data_ready_handler;
    trig = data->data_ready_trigger;
    if (!handler || !trig) {
        /* Do not enqueue samples before ZMK has registered a consumer. */
        data->partial_steps = 0;
        irq_unlock(key);
        return;
    }

    tick = qdec_nrfx_decode_sample(data, event.data.sample.value);
    if (tick == 0) {
        irq_unlock(key);
        return;
    }
    if (data->tick_count == QDEC_TICK_QUEUE_SIZE) {
        data->tick_queue_overflows++;
        irq_unlock(key);
        return;
    }

    data->tick_queue[data->tick_head] = tick;
    data->tick_head = (data->tick_head + 1) & (QDEC_TICK_QUEUE_SIZE - 1);
    data->tick_count++;
    irq_unlock(key);
    handler(dev, trig);
}

'''

    text = replace_region(text, "static void qdec_nrfx_event_handler(", "static void qdec_nrfx_gpio_ctrl(", event_handler)

    # The exact nrfx revision enables automatic accumulator clearing only
    # when reportper_inten is true. We restore the hardware shortcut explicitly,
    # while keeping report interrupts disabled to avoid duplicate notifications.
    init_anchor = "\tqdec_nrfx_gpio_ctrl(dev, true);\n\tnrfx_qdec_enable(&dev_config->qdec);"
    if text.count(init_anchor) != 1:
        fail("unexpected QDEC init sequence; no changes made")
    text = text.replace(
        init_anchor,
        "\t/* Clear hardware ACC/ACCDBL periodically without report IRQs. */\n"
        "\tnrf_qdec_shorts_enable(dev_config->qdec.p_reg,\n"
        "\t\t\t       NRF_QDEC_SHORT_REPORTRDY_READCLRACC_MASK);\n"
        + init_anchor,
        1,
    )

    # A 1.024 ms hardware filter is a starting compromise: faster sampling
    # than the old 2.048 ms, with stable-input filtering instead of a click cooldown.
    old_sample = ".sampleper = NRF_QDEC_SAMPLEPER_2048US,"
    if text.count(old_sample) != 1 or text.count(".reportper_inten = true,") != 1:
        fail("unexpected QDEC configuration; no changes made")
    text = text.replace(old_sample, ".sampleper = NRF_QDEC_SAMPLEPER_1024US,", 1)
    text = text.replace(
        ".reportper_inten = true,",
        ".dbfen = true, \\\n\t\t\t.sample_inten = true, \\\n\t\t\t.reportper_inten = false,",
        1,
    )

    # Two edges per detent is deliberately board-specific. Fail at compile time
    # if the overlay is changed to a different resolution.
    anchor = "BUILD_ASSERT(QDEC_PROP(idx, steps) > 0,"
    if text.count(anchor) != 1:
        fail("cannot locate QDEC resolution assertion")
    text = text.replace(
        anchor,
        'BUILD_ASSERT(QDEC_PROP(idx, steps) == 48, "Corne QDEC V2 requires 48 steps"); \\\n\t'
        + anchor,
        1,
    )

    # Never carry an incomplete detent through suspend/resume.
    pm_anchor = "\tcase PM_DEVICE_ACTION_RESUME:\n"
    if text.count(pm_anchor) != 1:
        fail("unexpected QDEC PM sequence; no changes made")
    text = text.replace(pm_anchor, pm_anchor +
        "\t\t/* Drop an unfinished pre-suspend detent before restarting QDEC. */\n"
        "\t\t{\n"
        "\t\t\tstruct qdec_nrfx_data *data = dev->data;\n"
        "\t\t\tunsigned int key = irq_lock();\n"
        "\t\t\tdata->partial_steps = 0;\n"
        "\t\t\tirq_unlock(key);\n"
        "\t\t}\n", 1)

    verify(text)
    driver.write_text(text, encoding="utf-8", newline="\n")
    print("QDEC V2 debounce, detent FIFO and accumulator clearing applied and verified.")


if __name__ == "__main__":
    main()
