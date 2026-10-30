#include "led_logic.h"

// Half-sine for the breathing pattern: 60 steps x 50 ms = 3 s. Steps 33..59 are zero, so the LED
// is fully off for the second half of the cycle ("breathe in, pause").
static const uint16_t kBreatheLut[60] = {0,    142,  284,  424,  561,  693,  819,  938,  1048, 1148, 1238, 1317,
                                         1383, 1437, 1478, 1505, 1518, 1518, 1505, 1478, 1437, 1383, 1317, 1238,
                                         1148, 1048, 938,  819,  693,  561,  424,  284,  142,  0,    0,    0,
                                         0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
                                         0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0};

void led_compute(const LedInputs &in, LedPattern out[LED_CHANNEL_COUNT])
{
    for (int ch = 0; ch < LED_CHANNEL_COUNT; ch++) out[ch] = PAT_OFF;

    // ── GREEN: Node B itself (the RED lamp takes over on a fault) ───────────
    if (in.any_fault || in.actuator_fault) {
        // green stays dark
    } else if (in.heap_warn || in.sd_warn) {
        out[LED_CH_NODE_B_GREEN] = PAT_BLINK_SLOW;
    } else if (!in.wifi_up) {
        out[LED_CH_NODE_B_GREEN] = PAT_BLINK_DOUBLE;
    } else {
        out[LED_CH_NODE_B_GREEN] = PAT_BREATHE;
    }

    // ── RED: fault ──────────────────────────────────────────────────────────
    if (in.actuator_fault) {
        out[LED_CH_FAULT_RED] = PAT_BLINK_FAST;
    } else if (in.any_fault) {
        out[LED_CH_FAULT_RED] = PAT_SOLID;
    }

    // ── BLUE: Node A link ───────────────────────────────────────────────────
    if (in.node_a_alive) {
        out[LED_CH_NODE_A_BLUE] = PAT_SOLID;
    } else if (in.node_a_seen) {
        out[LED_CH_NODE_A_BLUE] = PAT_BLINK_SLOW;  // had a link, lost it
    }

    // ── WHITE: Node C link and pump ─────────────────────────────────────────
    if (in.node_c_alive) {
        out[LED_CH_NODE_C_WHITE] = in.pump_running ? PAT_BLINK_FAST : PAT_SOLID;
    } else if (in.node_c_seen) {
        out[LED_CH_NODE_C_WHITE] = PAT_BLINK_SLOW;  // had a link, lost it
    }

    // ── YELLOW: attention ───────────────────────────────────────────────────
    if (in.manual_stop) {
        out[LED_CH_ATTN_YELLOW] = PAT_SOLID;
    } else if (in.battery_low) {
        out[LED_CH_ATTN_YELLOW] = PAT_BLINK_SLOW;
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
        case PAT_BLINK_DOUBLE: {  // 100 ms on, 100 ms off, 100 ms on, then 800 ms off
            const uint32_t t = tick % 20;
            return (t < 2 || (t >= 4 && t < 6)) ? LED_PWM_MAX : 0;
        }
        case PAT_OFF:
        default: return 0;
    }
}

uint16_t led_channel_duty(uint16_t level, bool common_anode)
{
    if (level > LED_PWM_MAX) level = LED_PWM_MAX;
    return common_anode ? (uint16_t)(LED_PWM_MAX - level) : level;
}
