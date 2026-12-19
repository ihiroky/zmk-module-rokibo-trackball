/*
 * Copyright (c) 2026 ihiroky
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Scroll settings shared by every trackball processor instance. */
struct rokibo_trackball_settings {
    /* Bit i selects keymap layer ID i for scrolling. */
    uint32_t scroll_layers;
    /* Sensor counts per wheel tick. */
    uint32_t scroll_tick;
    bool invert_scroll_x;
};

/* Devicetree values of the first trackball processor. */
void rokibo_trackball_get_defaults(struct rokibo_trackball_settings *settings);
void rokibo_trackball_get_settings(struct rokibo_trackball_settings *settings);
int rokibo_trackball_set_settings(const struct rokibo_trackball_settings *settings);
