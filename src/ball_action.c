/*
 * SPDX-License-Identifier: MIT
 *
 * トラックボールの動きをキー入力などに変える input processor。
 * zmk-pmw3610-driver (kumamuk-git) の ball action の動作を引き継いだもの。
 */

#define DT_DRV_COMPAT roba_input_processor_ball_action

#include <stdlib.h>

#include <zephyr/device.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <drivers/input_processor.h>
#include <zmk/behavior.h>
#include <zmk/behavior_queue.h>
#include <zmk/event_manager.h>
#include <zmk/events/layer_state_changed.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/keymap.h>
#include <zmk/virtual_key_position.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

enum { DIR_RIGHT, DIR_LEFT, DIR_UP, DIR_DOWN, DIR_COUNT };

struct ball_action_config {
    uint8_t index;
    int32_t tick;
    uint32_t tap_ms;
    uint32_t wait_ms;
    struct zmk_behavior_binding bindings[DIR_COUNT];
};

struct ball_action_data {
    int32_t dx;
    int32_t dy;
    atomic_t reset;
};

static int ball_action_handle_event(const struct device *dev, struct input_event *event,
                                    uint32_t param1, uint32_t param2,
                                    struct zmk_input_processor_state *state) {
    const struct ball_action_config *cfg = dev->config;
    struct ball_action_data *data = dev->data;

    if (event->type != INPUT_EV_REL ||
        (event->code != INPUT_REL_X && event->code != INPUT_REL_Y)) {
        return ZMK_INPUT_PROC_CONTINUE;
    }

    if (atomic_cas(&data->reset, 1, 0)) {
        data->dx = 0;
        data->dy = 0;
    }

    if (event->code == INPUT_REL_X) {
        data->dx += event->value;
    } else {
        data->dy += event->value;
    }

    const bool sync = event->sync;

    // レイヤー別の設定では ZMK_INPUT_PROC_STOP を返してもカーソル移動が止まらないため、
    // 移動量を消し、マウスの入力として送信されないようにする
    event->value = 0;
    event->sync = false;

    if (!sync) {
        return ZMK_INPUT_PROC_STOP;
    }

    int dir;
    if (abs(data->dx) > cfg->tick) {
        dir = data->dx > 0 ? DIR_RIGHT : DIR_LEFT;
    } else if (abs(data->dy) > cfg->tick) {
        dir = data->dy > 0 ? DIR_DOWN : DIR_UP;
    } else {
        return ZMK_INPUT_PROC_STOP;
    }

    data->dx = 0;
    data->dy = 0;

    struct zmk_behavior_binding_event behavior_event = {
        .position = ZMK_VIRTUAL_KEY_POSITION_BEHAVIOR_INPUT_PROCESSOR(state->input_device_index,
                                                                      cfg->index),
        .timestamp = k_uptime_get(),
#if IS_ENABLED(CONFIG_ZMK_SPLIT)
        .source = ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL,
#endif
    };

    // 押すほうだけがキューに入ると、キーが押されたままになる
    int ret = zmk_behavior_queue_add(&behavior_event, cfg->bindings[dir], true, cfg->tap_ms);
    if (ret < 0) {
        LOG_WRN("Failed to queue ball action press: %d", ret);
        return ZMK_INPUT_PROC_STOP;
    }
    ret = zmk_behavior_queue_add(&behavior_event, cfg->bindings[dir], false, cfg->wait_ms);
    if (ret < 0) {
        LOG_ERR("Failed to queue ball action release: %d", ret);
        zmk_behavior_invoke_binding(&cfg->bindings[dir], behavior_event, false);
    }

    return ZMK_INPUT_PROC_STOP;
}

static const struct zmk_input_processor_driver_api ball_action_driver_api = {
    .handle_event = ball_action_handle_event,
};

#define BALL_ACTION_INST(n)                                                                        \
    BUILD_ASSERT(DT_INST_PROP_LEN(n, bindings) == DIR_COUNT,                                       \
                 "bindings must have 4 elements: right, left, up, down");                          \
    static struct ball_action_data ball_action_data_##n;                                           \
    static const struct ball_action_config ball_action_config_##n = {                              \
        .index = n,                                                                                \
        .tick = DT_INST_PROP(n, tick),                                                             \
        .tap_ms = DT_INST_PROP(n, tap_ms),                                                         \
        .wait_ms = DT_INST_PROP(n, wait_ms),                                                       \
        .bindings = {LISTIFY(4, ZMK_KEYMAP_EXTRACT_BINDING, (, ), DT_DRV_INST(n))},                \
    };                                                                                             \
    DEVICE_DT_INST_DEFINE(n, NULL, NULL, &ball_action_data_##n, &ball_action_config_##n,           \
                          POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT,                        \
                          &ball_action_driver_api);

DT_INST_FOREACH_STATUS_OKAY(BALL_ACTION_INST)

// レイヤーが切り替わったら、途中まで溜まった移動量を捨てる
#define BALL_ACTION_RESET(n) atomic_set(&ball_action_data_##n.reset, 1);

static int ball_action_layer_listener(const zmk_event_t *eh) {
    DT_INST_FOREACH_STATUS_OKAY(BALL_ACTION_RESET)
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(roba_ball_action, ball_action_layer_listener);
ZMK_SUBSCRIPTION(roba_ball_action, zmk_layer_state_changed);
