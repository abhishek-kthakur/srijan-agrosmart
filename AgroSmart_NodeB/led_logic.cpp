#include "led_logic.h"

const RgbColor LED_COLOR_OFF   = {0, 0, 0};
const RgbColor LED_COLOR_GREEN = {0, 255, 0};
const RgbColor LED_COLOR_AMBER = {255, 90, 0};
const RgbColor LED_COLOR_RED   = {255, 0, 0};
const RgbColor LED_COLOR_BLUE  = {0, 0, 255};
const RgbColor LED_COLOR_CYAN  = {0, 255, 255};
const RgbColor LED_COLOR_TEAL  = {0, 200, 150};

// Half-sine for the breathing pattern: 60 steps x 50 ms = 3 s. Steps 33..59 are zero, so the LED
// is fully off for the second half of the cycle ("breathe in, pause").
static const uint16_t kBreatheLut[60] = {0,    142,  284,  424,  561,  693,  819,  938,  1048, 1148, 1238, 1317,
                                         1383, 1437, 1478, 1505, 1518, 1518, 1505, 1478, 1437, 1383, 1317, 1238,
                                         1148, 1048, 938,  819,  693,  561,  424,  284,  142,  0,    0,    0,
                                         0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
                                         0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0};

static LedState make(RgbColor color, LedPattern pattern)
{
    LedState s;
    s.color   = color;
    s.pattern = pattern;
    return s;
}

void led_compute(const LedInputs &in, LedState out[LED_COUNT])
{
    // ── LED 0: overall system health ────────────────────────────────────────
    if (in.any_fault || in.actuator_fault) {
        out[LED_IDX_SYSTEM] = make(LED_COLOR_RED, PAT_SOLID);
    } else if (in.heap_warn || in.sd_warn || in.battery_low) {
        out[LED_IDX_SYSTEM] = make(LED_COLOR_AMBER, PAT_BLINK_SLOW);
    } else {
        out[LED_IDX_SYSTEM] = make(LED_COLOR_GREEN, PAT_BREATHE);
    }

    // ── LED 1: radio links (colour) and WiFi (solid vs slow blink) ──────────
    const bool anyAlive = in.node_a_alive || in.node_c_alive;
    const bool anySeen  = in.node_a_seen || in.node_c_seen;
    if (in.node_a_alive && in.node_c_alive) {
        out[LED_IDX_LINKS] = make(LED_COLOR_BLUE, in.wifi_up ? PAT_SOLID : PAT_BLINK_SLOW);
    } else if (anyAlive) {
        out[LED_IDX_LINKS] = make(LED_COLOR_CYAN, in.wifi_up ? PAT_SOLID : PAT_BLINK_SLOW);
    } else if (anySeen) {
        out[LED_IDX_LINKS] = make(LED_COLOR_RED, PAT_BLINK_SLOW);  // had a link, lost it
    } else {
        out[LED_IDX_LINKS] = make(LED_COLOR_OFF, PAT_OFF);  // nothing heard since boot
    }

    // ── LED 2: pump / actuator ──────────────────────────────────────────────
    if (in.actuator_fault) {
        out[LED_IDX_PUMP] = make(LED_COLOR_RED, PAT_BLINK_FAST);
    } else if (in.pump_running) {
        out[LED_IDX_PUMP] = make(LED_COLOR_TEAL, PAT_BLINK_FAST);
    } else if (in.manual_stop) {
        out[LED_IDX_PUMP] = make(LED_COLOR_AMBER, PAT_BLINK_SLOW);
    } else {
        out[LED_IDX_PUMP] = make(LED_COLOR_OFF, PAT_OFF);
    }
}

uint16_t led_pattern_level(LedPattern pattern, uint32_t tick)
{
    switch (pattern) {
        case PAT_SOLID: return LED_PWM_MAX;
        case PAT_DIM: return LED_PWM_DIM_LEVEL;
        case PAT_BLINK_SLOW: return (tick % 20) < 12 ? LED_PWM_MAX : 0;  // 600 ms on, 400 ms off
        case PAT_BLINK_FAST: return (tick % 5) < 2 ? LED_PWM_MAX : 0;    // 100 ms on, 150 ms off
        case PAT_BREATHE: return kBreatheLut[tick % 60];
        case PAT_OFF:
        default: return 0;
    }
}

uint16_t led_channel_duty(uint8_t component, uint16_t level, bool common_anode)
{
    if (level > LED_PWM_MAX) level = LED_PWM_MAX;
    uint32_t duty = ((uint32_t)component * level) / 255u;
    if (duty > LED_PWM_MAX) duty = LED_PWM_MAX;
    return common_anode ? (uint16_t)(LED_PWM_MAX - duty) : (uint16_t)duty;
}
