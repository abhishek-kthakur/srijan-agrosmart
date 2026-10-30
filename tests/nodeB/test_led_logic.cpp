// Host test for AgroSmart_NodeB/led_logic.cpp
#include <stdint.h>
#include <string.h>
#include "mini_test.h"
#include "led_logic.h"

static LedInputs quiet()
{
    LedInputs in;
    memset(&in, 0, sizeof(in));
    in.wifi_up = true;  // a healthy, connected Node B
    return in;
}

// True if channel `lit` shows `pattern` and every other channel is dark.
static bool onlyThis(const LedPattern p[LED_CHANNEL_COUNT], int lit, LedPattern pattern)
{
    for (int ch = 0; ch < LED_CHANNEL_COUNT; ch++) {
        if (ch == lit ? p[ch] != pattern : p[ch] != PAT_OFF) return false;
    }
    return true;
}

TEST(channel_order_is_the_documented_wiring)
{
    CHECK_EQ(LED_CHANNEL_COUNT, 5);
    CHECK_EQ(LED_CH_NODE_B_GREEN, 0);
    CHECK_EQ(LED_CH_FAULT_RED, 1);
    CHECK_EQ(LED_CH_NODE_A_BLUE, 2);
    CHECK_EQ(LED_CH_NODE_C_WHITE, 3);
    CHECK_EQ(LED_CH_ATTN_YELLOW, 4);
}

TEST(healthy_connected_node_b_breathes_green_and_nothing_else_is_lit)
{
    LedPattern p[LED_CHANNEL_COUNT];
    led_compute(quiet(), p);
    CHECK(onlyThis(p, LED_CH_NODE_B_GREEN, PAT_BREATHE));
}

TEST(node_b_green_priority_warning_then_wifi_down_then_healthy)
{
    LedPattern p[LED_CHANNEL_COUNT];
    LedInputs in = quiet();
    in.wifi_up   = false;
    led_compute(in, p);
    CHECK(onlyThis(p, LED_CH_NODE_B_GREEN, PAT_BLINK_DOUBLE));

    in.heap_warn = true;  // a warning outranks "WiFi down"
    led_compute(in, p);
    CHECK(onlyThis(p, LED_CH_NODE_B_GREEN, PAT_BLINK_SLOW));
    in         = quiet();
    in.sd_warn = true;
    led_compute(in, p);
    CHECK(onlyThis(p, LED_CH_NODE_B_GREEN, PAT_BLINK_SLOW));
}

TEST(faults_light_red_and_darken_green)
{
    LedPattern p[LED_CHANNEL_COUNT];
    LedInputs in = quiet();
    in.any_fault = true;
    in.heap_warn = true;  // a fault outranks a warning
    led_compute(in, p);
    CHECK(onlyThis(p, LED_CH_FAULT_RED, PAT_SOLID));

    in                = quiet();
    in.actuator_fault = true;
    led_compute(in, p);
    CHECK(onlyThis(p, LED_CH_FAULT_RED, PAT_BLINK_FAST));

    in.any_fault = true;  // both: the actuator fault is the more urgent pattern
    led_compute(in, p);
    CHECK(p[LED_CH_FAULT_RED] == PAT_BLINK_FAST);
    CHECK(p[LED_CH_NODE_B_GREEN] == PAT_OFF);
}

TEST(node_a_blue_solid_when_heard_slow_blink_when_stale_off_when_never_heard)
{
    LedPattern p[LED_CHANNEL_COUNT];
    LedInputs in = quiet();
    led_compute(in, p);
    CHECK(p[LED_CH_NODE_A_BLUE] == PAT_OFF);  // never heard

    in.node_a_alive = in.node_a_seen = true;
    led_compute(in, p);
    CHECK(p[LED_CH_NODE_A_BLUE] == PAT_SOLID);

    in.node_a_alive = false;  // seen before, now stale
    led_compute(in, p);
    CHECK(p[LED_CH_NODE_A_BLUE] == PAT_BLINK_SLOW);
}

TEST(node_c_white_solid_when_idle_fast_when_pumping_slow_when_stale)
{
    LedPattern p[LED_CHANNEL_COUNT];
    LedInputs in = quiet();
    led_compute(in, p);
    CHECK(p[LED_CH_NODE_C_WHITE] == PAT_OFF);  // never heard

    in.node_c_alive = in.node_c_seen = true;
    led_compute(in, p);
    CHECK(p[LED_CH_NODE_C_WHITE] == PAT_SOLID);

    in.pump_running = true;
    led_compute(in, p);
    CHECK(p[LED_CH_NODE_C_WHITE] == PAT_BLINK_FAST);

    in.node_c_alive = false;  // stale: a stale pump report must not look like a running pump
    led_compute(in, p);
    CHECK(p[LED_CH_NODE_C_WHITE] == PAT_BLINK_SLOW);
}

TEST(yellow_attention_stop_latched_beats_battery_gate)
{
    LedPattern p[LED_CHANNEL_COUNT];
    LedInputs in = quiet();
    led_compute(in, p);
    CHECK(p[LED_CH_ATTN_YELLOW] == PAT_OFF);

    in.battery_low = true;
    led_compute(in, p);
    CHECK(p[LED_CH_ATTN_YELLOW] == PAT_BLINK_SLOW);

    in.manual_stop = true;
    led_compute(in, p);
    CHECK(p[LED_CH_ATTN_YELLOW] == PAT_SOLID);
}

TEST(battery_gate_shows_on_yellow_and_leaves_node_b_green_alone)
{
    LedPattern p[LED_CHANNEL_COUNT];
    LedInputs in   = quiet();
    in.battery_low = true;
    led_compute(in, p);
    CHECK(p[LED_CH_NODE_B_GREEN] == PAT_BREATHE);  // the gate is Node C's matter: yellow, not green
}

TEST(lamps_are_independent)
{
    LedPattern p[LED_CHANNEL_COUNT];
    LedInputs in    = quiet();
    in.node_a_alive = in.node_a_seen = true;
    in.node_c_alive = in.node_c_seen = true;
    in.pump_running                  = true;
    in.manual_stop                   = true;
    led_compute(in, p);
    CHECK(p[LED_CH_NODE_B_GREEN] == PAT_BREATHE);
    CHECK(p[LED_CH_FAULT_RED] == PAT_OFF);
    CHECK(p[LED_CH_NODE_A_BLUE] == PAT_SOLID);
    CHECK(p[LED_CH_NODE_C_WHITE] == PAT_BLINK_FAST);
    CHECK(p[LED_CH_ATTN_YELLOW] == PAT_SOLID);
}

TEST(node_b_is_never_blank_for_any_input_combination)
{
    // Every one of the 4096 input combinations: green or red is always showing something, so a
    // dark panel can only mean "no power" or "firmware not running".
    for (uint32_t bits = 0; bits < (1u << 12); bits++) {
        LedInputs in;
        in.any_fault      = (bits & 1u) != 0;
        in.actuator_fault = (bits & 2u) != 0;
        in.heap_warn      = (bits & 4u) != 0;
        in.sd_warn        = (bits & 8u) != 0;
        in.battery_low    = (bits & 16u) != 0;
        in.wifi_up        = (bits & 32u) != 0;
        in.node_a_alive   = (bits & 64u) != 0;
        in.node_c_alive   = (bits & 128u) != 0;
        in.node_a_seen    = (bits & 256u) != 0;
        in.node_c_seen    = (bits & 512u) != 0;
        in.pump_running   = (bits & 1024u) != 0;
        in.manual_stop    = (bits & 2048u) != 0;
        LedPattern p[LED_CHANNEL_COUNT];
        led_compute(in, p);
        CHECK(p[LED_CH_NODE_B_GREEN] != PAT_OFF || p[LED_CH_FAULT_RED] != PAT_OFF);
        CHECK(!(p[LED_CH_NODE_B_GREEN] != PAT_OFF && p[LED_CH_FAULT_RED] != PAT_OFF));  // never both
    }
}

TEST(pattern_timing_matches_the_documented_rates)
{
    // 50 ms per tick. Slow blink: 12 on / 8 off of 20. Fast blink: 2 on / 3 off of 5.
    int on = 0;
    for (uint32_t t = 0; t < 20; t++) {
        if (led_pattern_level(PAT_BLINK_SLOW, t) == LED_PWM_MAX) on++;
    }
    CHECK_EQ(on, 12);
    on = 0;
    for (uint32_t t = 0; t < 5; t++) {
        if (led_pattern_level(PAT_BLINK_FAST, t) == LED_PWM_MAX) on++;
    }
    CHECK_EQ(on, 2);
    CHECK_EQ(led_pattern_level(PAT_SOLID, 7), LED_PWM_MAX);
    CHECK_EQ(led_pattern_level(PAT_OFF, 7), 0);
    CHECK_EQ(led_pattern_level(PAT_DIM, 7), LED_PWM_DIM_LEVEL);
    CHECK_EQ(led_pattern_level(PAT_BLINK_SLOW, 0), led_pattern_level(PAT_BLINK_SLOW, 20));  // periodic
    CHECK_EQ(led_pattern_level(PAT_BLINK_FAST, 3), led_pattern_level(PAT_BLINK_FAST, 3 + 5 * 1000));
}

TEST(double_blink_is_two_short_flashes_then_a_pause)
{
    // 20 ticks (1 s): on for ticks 0-1 and 4-5, dark for the other 16.
    for (uint32_t t = 0; t < 20; t++) {
        const bool expectOn = (t < 2) || (t >= 4 && t < 6);
        CHECK_EQ(led_pattern_level(PAT_BLINK_DOUBLE, t), expectOn ? LED_PWM_MAX : 0);
    }
    CHECK_EQ(led_pattern_level(PAT_BLINK_DOUBLE, 5), led_pattern_level(PAT_BLINK_DOUBLE, 5 + 20 * 1000));  // periodic
}

TEST(breathing_ramps_up_then_rests_dark_and_stays_in_range)
{
    uint16_t peak = 0;
    for (uint32_t t = 0; t < 60; t++) {
        uint16_t v = led_pattern_level(PAT_BREATHE, t);
        CHECK(v <= LED_PWM_MAX);
        if (v > peak) peak = v;
    }
    CHECK(peak > 1000);
    for (uint32_t t = 33; t < 60; t++) {
        CHECK_EQ(led_pattern_level(PAT_BREATHE, t), 0);  // the dark half of the cycle
    }
    CHECK_EQ(led_pattern_level(PAT_BREATHE, 5), led_pattern_level(PAT_BREATHE, 65));  // 60-tick period
    CHECK(led_pattern_level((LedPattern)200, 3) == 0);                                // unknown pattern is dark
}

TEST(source_wiring_passes_the_level_through)
{
    CHECK_EQ(led_channel_duty(LED_PWM_MAX, false), LED_PWM_MAX);
    CHECK_EQ(led_channel_duty(0, false), 0);
    CHECK_EQ(led_channel_duty(2048, false), 2048);
    CHECK(led_channel_duty(9999, false) == LED_PWM_MAX);  // out-of-range level clamps
}

TEST(sink_wiring_inverts_every_duty_including_dark)
{
    CHECK_EQ(led_channel_duty(LED_PWM_MAX, true), 0);  // lit = pin held LOW
    CHECK_EQ(led_channel_duty(0, true), LED_PWM_MAX);  // dark = pin held HIGH
    CHECK_EQ(led_channel_duty(9999, true), 0);         // clamped, then inverted
    for (uint16_t level = 0; level <= LED_PWM_MAX; level += 273) {
        CHECK_EQ(led_channel_duty(level, true) + led_channel_duty(level, false), LED_PWM_MAX);  // mirror images
    }
}

int main()
{
    RUN(channel_order_is_the_documented_wiring);
    RUN(healthy_connected_node_b_breathes_green_and_nothing_else_is_lit);
    RUN(node_b_green_priority_warning_then_wifi_down_then_healthy);
    RUN(faults_light_red_and_darken_green);
    RUN(node_a_blue_solid_when_heard_slow_blink_when_stale_off_when_never_heard);
    RUN(node_c_white_solid_when_idle_fast_when_pumping_slow_when_stale);
    RUN(yellow_attention_stop_latched_beats_battery_gate);
    RUN(battery_gate_shows_on_yellow_and_leaves_node_b_green_alone);
    RUN(lamps_are_independent);
    RUN(node_b_is_never_blank_for_any_input_combination);
    RUN(pattern_timing_matches_the_documented_rates);
    RUN(double_blink_is_two_short_flashes_then_a_pause);
    RUN(breathing_ramps_up_then_rests_dark_and_stays_in_range);
    RUN(source_wiring_passes_the_level_through);
    RUN(sink_wiring_inverts_every_duty_including_dark);
    return TEST_SUMMARY();
}
