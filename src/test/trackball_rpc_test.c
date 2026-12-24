/*
 * Copyright (c) 2026 ihiroky
 *
 * SPDX-License-Identifier: MIT
 *
 * Test only: drives the Studio RPC handler through the registered custom
 * subsystem after custom settings are loaded.
 */

#include <string.h>

#include <pb_decode.h>
#include <pb_encode.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/iterable_sections.h>

#include <cormoran/zmk/custom_settings.h>
#include <rokibo/trackball/trackball.h>
#include <rokibo/trackball/trackball.pb.h>
#include <zmk/event_manager.h>
#include <zmk/studio/custom.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

typedef rokibo_trackball_Request Request;
typedef rokibo_trackball_Response Response;

static bool read_payload(pb_istream_t *stream, const pb_field_t *field, void **arg) {
    pb_istream_t *payload = *arg;
    static uint8_t bytes[128];
    size_t size = stream->bytes_left;
    if (size > sizeof(bytes) || !pb_read(stream, bytes, size)) {
        return false;
    }
    *payload = pb_istream_from_buffer(bytes, size);
    return true;
}

static bool call(const Request *request, Response *response) {
    const struct zmk_rpc_custom_subsystem *found = NULL;
    STRUCT_SECTION_FOREACH(zmk_rpc_custom_subsystem, subsystem) {
        if (strcmp(subsystem->identifier, "rokibo__trackball") == 0) {
            found = subsystem;
        }
    }
    if (!found) {
        return false;
    }

    zmk_custom_CallRequest raw = zmk_custom_CallRequest_init_zero;
    pb_ostream_t out = pb_ostream_from_buffer(raw.payload.bytes, sizeof(raw.payload.bytes));
    if (!pb_encode(&out, rokibo_trackball_Request_fields, request)) {
        return false;
    }
    raw.payload.size = out.bytes_written;

    zmk_custom_CallResponse wrapped = zmk_custom_CallResponse_init_zero;
    if (!found->handler(&raw, &wrapped.payload)) {
        return false;
    }
    uint8_t encoded[160];
    out = pb_ostream_from_buffer(encoded, sizeof(encoded));
    if (!pb_encode(&out, zmk_custom_CallResponse_fields, &wrapped)) {
        return false;
    }

    pb_istream_t payload;
    zmk_custom_CallResponse unwrapped = zmk_custom_CallResponse_init_zero;
    unwrapped.payload.funcs.decode = read_payload;
    unwrapped.payload.arg = &payload;
    pb_istream_t in = pb_istream_from_buffer(encoded, out.bytes_written);
    *response = (Response)rokibo_trackball_Response_init_zero;
    return pb_decode(&in, zmk_custom_CallResponse_fields, &unwrapped) &&
           pb_decode(&payload, rokibo_trackball_Response_fields, response);
}

#define EXPECT(cond, name)                                                                         \
    do {                                                                                           \
        if (cond) {                                                                                \
            LOG_INF("PASS: %s", name);                                                             \
        } else {                                                                                   \
            LOG_ERR("FAIL: %s", name);                                                             \
        }                                                                                          \
    } while (0)

static void run(void) {
    Request req;
    Response resp;
    const rokibo_trackball_Info *info = &resp.response_type.info;

    req = (Request){.which_request_type = rokibo_trackball_Request_get_info_tag};
    EXPECT(call(&req, &resp) && resp.which_response_type == rokibo_trackball_Response_info_tag &&
               info->config.scroll_layers == BIT(1) && info->config.scroll_tick == 16 &&
               info->config.invert_scroll_x && !info->unsaved && info->layer_count == 2,
           "get info reports the devicetree settings");

    req = (Request){.which_request_type = rokibo_trackball_Request_set_config_tag,
                    .request_type.set_config = {.has_config = true,
                                                .config = {.scroll_layers = BIT(5),
                                                           .scroll_tick = 8}}};
    EXPECT(call(&req, &resp) && resp.which_response_type == rokibo_trackball_Response_error_tag,
           "set rejects a layer the keymap does not have");

    req.request_type.set_config.config.scroll_layers = BIT(0) | BIT(1);
    EXPECT(call(&req, &resp) && info->unsaved && info->config.scroll_layers == 3 &&
               info->config.scroll_tick == 16 && info->config.invert_scroll_x &&
               info->defaults.scroll_tick == 16,
           "set changes only the scroll layers in RAM");

    struct rokibo_trackball_settings applied;
    rokibo_trackball_get_settings(&applied);
    EXPECT(applied.scroll_layers == 3 && applied.scroll_tick == 16 && applied.invert_scroll_x,
           "the processor uses the new settings");

    req = (Request){.which_request_type = rokibo_trackball_Request_save_tag};
    EXPECT(call(&req, &resp) && !info->unsaved, "save stores the changes");
}

static int test_load(struct settings_store *cs, const struct settings_load_arg *arg) { return 0; }

static int test_save(struct settings_store *cs, const char *name, const char *value,
                     size_t len) {
    LOG_INF("STORE: %s (%u bytes)", name, (unsigned)len);
    return 0;
}

static const struct settings_store_itf test_store_itf = {
    .csi_load = test_load,
    .csi_save = test_save,
};

static struct settings_store test_store = {.cs_itf = &test_store_itf};

int settings_backend_init(void) {
    settings_dst_register(&test_store);
    settings_src_register(&test_store);
    return 0;
}

static int on_initialized(const zmk_event_t *event) {
    run();
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(rokibo_trackball_rpc_test, on_initialized);
ZMK_SUBSCRIPTION(rokibo_trackball_rpc_test, zmk_custom_settings_initialized);
