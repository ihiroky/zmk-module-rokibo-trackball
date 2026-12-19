/*
 * Copyright (c) 2026 ihiroky
 *
 * SPDX-License-Identifier: MIT
 *
 * Input processor that turns trackball motion into wheel ticks while one of
 * the scroll layers is the highest active layer.
 */

#define DT_DRV_COMPAT rokibo_input_processor_trackball

#include <errno.h>
#include <stdlib.h>

#include <drivers/input_processor.h>
#include <zephyr/dt-bindings/input/input-event-codes.h>
#include <zephyr/kernel.h>
#include <zmk/keymap.h>

#include <rokibo/trackball/trackball.h>

#define LAYER_BIT(node, prop, i) | BIT(DT_PROP_BY_IDX(node, prop, i))
#define DEFAULT_SCROLL_LAYERS(inst) (0 DT_INST_FOREACH_PROP_ELEM(inst, scroll_layers, LAYER_BIT))

BUILD_ASSERT(DT_NUM_INST_STATUS_OKAY(DT_DRV_COMPAT) <= 1,
             "The scroll settings are shared; define one trackball processor");
BUILD_ASSERT(ZMK_KEYMAP_LAYERS_LEN <= 32, "Scroll layers must fit a 32-bit mask");

static const struct rokibo_trackball_settings defaults = {
    .scroll_layers = DEFAULT_SCROLL_LAYERS(0),
    .scroll_tick = DT_INST_PROP(0, scroll_tick),
    .invert_scroll_x = DT_INST_PROP(0, invert_scroll_x),
};

static struct k_spinlock settings_lock;
static struct rokibo_trackball_settings current = defaults;

void rokibo_trackball_get_defaults(struct rokibo_trackball_settings *settings) {
    *settings = defaults;
}

void rokibo_trackball_get_settings(struct rokibo_trackball_settings *settings) {
    K_SPINLOCK(&settings_lock) { *settings = current; }
}

int rokibo_trackball_set_settings(const struct rokibo_trackball_settings *settings) {
    if (settings->scroll_tick < 1 || settings->scroll_tick > INT16_MAX ||
        (settings->scroll_layers & ~BIT_MASK(ZMK_KEYMAP_LAYERS_LEN)) != 0) {
        return -EINVAL;
    }
    K_SPINLOCK(&settings_lock) { current = *settings; }
    return 0;
}

struct trackball_data {
    int32_t x;
    int32_t y;
    bool scrolling;
    bool awaiting_sync;
};

static int handle_motion(const struct device *dev, struct input_event *event, uint32_t param1,
                         uint32_t param2, struct zmk_input_processor_state *state) {
    struct trackball_data *data = dev->data;

    if (event->type != INPUT_EV_REL || (event->code != INPUT_REL_X && event->code != INPUT_REL_Y)) {
        return ZMK_INPUT_PROC_CONTINUE;
    }

    struct rokibo_trackball_settings settings;
    rokibo_trackball_get_settings(&settings);

    // X and Y arrive separately. Use one mode until the end of each motion report.
    if (!data->awaiting_sync || event->code == INPUT_REL_X) {
        zmk_keymap_layer_id_t layer =
            zmk_keymap_layer_index_to_id(zmk_keymap_highest_layer_active());
        bool scrolling =
            layer < ZMK_KEYMAP_LAYERS_LEN && (settings.scroll_layers & BIT(layer)) != 0;
        if (data->scrolling != scrolling) {
            data->x = 0;
            data->y = 0;
            data->scrolling = scrolling;
        }
    }
    data->awaiting_sync = !event->sync;

    if (!data->scrolling) {
        return ZMK_INPUT_PROC_CONTINUE;
    }

    if (event->code == INPUT_REL_X) {
        data->x += event->value;
    } else {
        data->y += event->value;
    }
    if (!event->sync) {
        return ZMK_INPUT_PROC_STOP;
    }

    int32_t tick = settings.scroll_tick;
    if (abs(data->y) > tick) {
        event->code = INPUT_REL_WHEEL;
        event->value = data->y > 0 ? -1 : 1;
    } else if (abs(data->x) > tick) {
        event->code = INPUT_REL_HWHEEL;
        event->value = (data->x > 0) == settings.invert_scroll_x ? 1 : -1;
    } else {
        return ZMK_INPUT_PROC_STOP;
    }
    data->x = 0;
    data->y = 0;
    return ZMK_INPUT_PROC_CONTINUE;
}

static const struct zmk_input_processor_driver_api trackball_api = {
    .handle_event = handle_motion,
};

#define TRACKBALL_DEFINE(inst)                                                                     \
    static struct trackball_data data_##inst;                                                      \
    DEVICE_DT_INST_DEFINE(inst, NULL, NULL, &data_##inst, NULL, POST_KERNEL,                       \
                          CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &trackball_api);

DT_INST_FOREACH_STATUS_OKAY(TRACKBALL_DEFINE)
