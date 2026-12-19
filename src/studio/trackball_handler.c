/*
 * Copyright (c) 2026 ihiroky
 *
 * SPDX-License-Identifier: MIT
 *
 * Studio RPC and storage for the trackball scroll settings. The values are
 * custom settings in the "rokibo__trackball" namespace; "scroll_layers" keeps
 * the key used by earlier firmware so saved layers survive an update.
 */

#include <errno.h>
#include <stdio.h>

#include <pb_decode.h>
#include <pb_encode.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

#include <cormoran/zmk/custom_settings.h>
#include <rokibo/trackball/trackball.h>
#include <rokibo/trackball/trackball.pb.h>
#include <zmk/event_manager.h>
#include <zmk/keymap.h>
#include <zmk/studio/core.h>
#include <zmk/studio/custom.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

BUILD_ASSERT(rokibo_trackball_Request_size <= CONFIG_ZMK_STUDIO_RPC_CUSTOM_SUBSYSTEM_REQUEST_PAYLOAD_MAX_BYTES,
             "The largest request must fit the Studio custom request payload");

#define NAMESPACE "rokibo__trackball"
#define DT_DRV_COMPAT rokibo_input_processor_trackball

#define LAYER_BIT(node, prop, i) | BIT(DT_PROP_BY_IDX(node, prop, i))
#define DEFAULT_SCROLL_LAYERS (0 DT_INST_FOREACH_PROP_ELEM(0, scroll_layers, LAYER_BIT))

BUILD_ASSERT(ZMK_KEYMAP_LAYERS_LEN <= 31, "Scroll layers must fit a positive int32 mask");

static bool trackball_handle_request(const zmk_custom_CallRequest *raw_request,
                                     pb_callback_t *encode_response);

// Reading is allowed while Studio is locked; changes require an unlocked session.
static struct zmk_rpc_custom_subsystem_meta trackball_meta = {
    ZMK_RPC_CUSTOM_SUBSYSTEM_UI_URLS(),
    .security = ZMK_STUDIO_RPC_HANDLER_UNSECURED,
};

ZMK_RPC_CUSTOM_SUBSYSTEM(rokibo__trackball, &trackball_meta, trackball_handle_request);

ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER(rokibo__trackball, rokibo_trackball_Response);

ZMK_CUSTOM_SETTING_DEFINE(trackball_scroll_layers, NAMESPACE, "scroll_layers",
                          ZMK_CUSTOM_SETTING_VALUE_TYPE_INT32,
                          ZMK_CUSTOM_SETTING_VALUE_INT32(DEFAULT_SCROLL_LAYERS),
                          ZMK_CUSTOM_SETTING_CONFIDENTIALITY_RPC_PUBLIC,
                          ZMK_CUSTOM_SETTING_PERMISSION_UNSECURE,
                          ZMK_CUSTOM_SETTING_PERMISSION_SECURE,
                          ZMK_CUSTOM_SETTING_RANGE_INT32(0, BIT_MASK(ZMK_KEYMAP_LAYERS_LEN)));

ZMK_CUSTOM_SETTING_DEFINE(trackball_scroll_tick, NAMESPACE, "scroll_tick",
                          ZMK_CUSTOM_SETTING_VALUE_TYPE_INT32,
                          ZMK_CUSTOM_SETTING_VALUE_INT32(DT_INST_PROP(0, scroll_tick)),
                          ZMK_CUSTOM_SETTING_CONFIDENTIALITY_RPC_PUBLIC,
                          ZMK_CUSTOM_SETTING_PERMISSION_UNSECURE,
                          ZMK_CUSTOM_SETTING_PERMISSION_SECURE,
                          ZMK_CUSTOM_SETTING_RANGE_INT32(1, INT16_MAX));

ZMK_CUSTOM_SETTING_DEFINE(trackball_invert_scroll_x, NAMESPACE, "invert_scroll_x",
                          ZMK_CUSTOM_SETTING_VALUE_TYPE_BOOL,
                          ZMK_CUSTOM_SETTING_VALUE_BOOL(DT_INST_PROP(0, invert_scroll_x)),
                          ZMK_CUSTOM_SETTING_CONFIDENTIALITY_RPC_PUBLIC,
                          ZMK_CUSTOM_SETTING_PERMISSION_UNSECURE,
                          ZMK_CUSTOM_SETTING_PERMISSION_SECURE, ZMK_CUSTOM_SETTING_NO_CONSTRAINT);

static const struct zmk_custom_setting *const settings[] = {
    &trackball_scroll_layers,
    &trackball_scroll_tick,
    &trackball_invert_scroll_x,
};

static void read_stored(struct rokibo_trackball_settings *out) {
    rokibo_trackball_get_defaults(out);
    int32_t number;
    bool flag;
    if (zmk_custom_setting_get_int32(&trackball_scroll_layers, &number) == 0) {
        out->scroll_layers = number;
    }
    if (zmk_custom_setting_get_int32(&trackball_scroll_tick, &number) == 0) {
        out->scroll_tick = number;
    }
    if (zmk_custom_setting_get_bool(&trackball_invert_scroll_x, &flag) == 0) {
        out->invert_scroll_x = flag;
    }
}

static int trackball_settings_changed(const zmk_event_t *event) {
    const struct zmk_custom_setting_changed *change = as_zmk_custom_setting_changed(event);
    bool relevant = !change;
    for (size_t i = 0; i < ARRAY_SIZE(settings); i++) {
        relevant |= change && change->setting == settings[i];
    }
    if (relevant) {
        struct rokibo_trackball_settings stored;
        read_stored(&stored);
        if (rokibo_trackball_set_settings(&stored) < 0) {
            LOG_WRN("Ignoring invalid trackball settings");
        }
    }
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(rokibo_trackball_settings, trackball_settings_changed);
ZMK_SUBSCRIPTION(rokibo_trackball_settings, zmk_custom_settings_initialized);
ZMK_SUBSCRIPTION(rokibo_trackball_settings, zmk_custom_setting_changed);

static rokibo_trackball_Config to_pb(const struct rokibo_trackball_settings *in) {
    return (rokibo_trackball_Config){
        .scroll_layers = in->scroll_layers,
        .scroll_tick = in->scroll_tick,
        .invert_scroll_x = in->invert_scroll_x,
    };
}

static int handle_get_info(rokibo_trackball_Response *resp) {
    struct rokibo_trackball_settings current, defaults;
    read_stored(&current);
    rokibo_trackball_get_defaults(&defaults);

    bool unsaved = false;
    for (size_t i = 0; i < ARRAY_SIZE(settings); i++) {
        unsaved |= zmk_custom_setting_has_unsaved_value(settings[i]);
    }

    resp->which_response_type = rokibo_trackball_Response_info_tag;
    resp->response_type.info = (rokibo_trackball_Info){
        .has_config = true,
        .config = to_pb(&current),
        .has_defaults = true,
        .defaults = to_pb(&defaults),
        .unsaved = unsaved,
        .layer_count = ZMK_KEYMAP_LAYERS_LEN,
    };
    return 0;
}

static int handle_set_config(const rokibo_trackball_SetConfigRequest *req,
                             rokibo_trackball_Response *resp) {
    if (!req->has_config) {
        return -EINVAL;
    }
    const rokibo_trackball_Config *in = &req->config;
    if (in->scroll_tick < 1 || in->scroll_tick > INT16_MAX ||
        (in->scroll_layers & ~BIT_MASK(ZMK_KEYMAP_LAYERS_LEN)) != 0) {
        return -EINVAL;
    }

    const enum zmk_custom_setting_write_mode mode = ZMK_CUSTOM_SETTING_WRITE_MODE_MEMORY;
    int ret = zmk_custom_setting_set_int32(&trackball_scroll_layers, in->scroll_layers, mode);
    if (ret == 0) {
        ret = zmk_custom_setting_set_int32(&trackball_scroll_tick, in->scroll_tick, mode);
    }
    if (ret == 0) {
        ret = zmk_custom_setting_set_bool(&trackball_invert_scroll_x, in->invert_scroll_x, mode);
    }
    return ret < 0 ? ret : handle_get_info(resp);
}

// Save or drop only the changed values, so unchanged ones never rewrite flash.
static int handle_scope(bool save, rokibo_trackball_Response *resp) {
    int first_error = 0;
    for (size_t i = 0; i < ARRAY_SIZE(settings); i++) {
        if (!zmk_custom_setting_has_unsaved_value(settings[i])) {
            continue;
        }
        int ret = save ? zmk_custom_setting_save(settings[i]) : zmk_custom_setting_discard(settings[i]);
        if (ret < 0 && first_error == 0) {
            first_error = ret;
        }
    }
    return first_error < 0 ? first_error : handle_get_info(resp);
}

static void set_error(rokibo_trackball_Response *resp, const char *message) {
    resp->which_response_type = rokibo_trackball_Response_error_tag;
    snprintf(resp->response_type.error.message, sizeof(resp->response_type.error.message), "%s",
             message);
}

static bool trackball_handle_request(const zmk_custom_CallRequest *raw_request,
                                     pb_callback_t *encode_response) {
    rokibo_trackball_Response *resp =
        ZMK_RPC_CUSTOM_SUBSYSTEM_RESPONSE_BUFFER_ALLOCATE(rokibo__trackball, encode_response);

    rokibo_trackball_Request req = rokibo_trackball_Request_init_zero;
    pb_istream_t stream =
        pb_istream_from_buffer(raw_request->payload.bytes, raw_request->payload.size);
    if (!pb_decode(&stream, rokibo_trackball_Request_fields, &req)) {
        LOG_WRN("Failed to decode trackball request: %s", PB_GET_ERROR(&stream));
        set_error(resp, "Failed to decode request");
        return true;
    }

    if (req.which_request_type != rokibo_trackball_Request_get_info_tag &&
        zmk_studio_core_get_lock_state() != ZMK_STUDIO_CORE_LOCK_STATE_UNLOCKED) {
        set_error(resp, "Studio must be unlocked to change trackball settings");
        return true;
    }

    // Writes raise a custom-settings notification; this response already reports the change.
    zmk_custom_settings_notify_suppress_begin();

    int ret;
    switch (req.which_request_type) {
    case rokibo_trackball_Request_get_info_tag:
        ret = handle_get_info(resp);
        break;
    case rokibo_trackball_Request_set_config_tag:
        ret = handle_set_config(&req.request_type.set_config, resp);
        break;
    case rokibo_trackball_Request_save_tag:
        ret = handle_scope(true, resp);
        break;
    case rokibo_trackball_Request_discard_tag:
        ret = handle_scope(false, resp);
        break;
    default:
        ret = -ENOTSUP;
        break;
    }

    zmk_custom_settings_notify_suppress_end();

    if (ret < 0) {
        LOG_WRN("Trackball request %d failed: %d", req.which_request_type, ret);
        set_error(resp, ret == -EINVAL    ? "Invalid trackball settings"
                        : ret == -ENOTSUP ? "Unsupported request"
                                          : "Failed to process request");
    }
    return true;
}
