// Host test for AgroSmart_NodeB/led_logic.cpp
#include <stdint.h>
#include <string.h>
#include "mini_test.h"
#include "led_logic.h"

static LedInputs quiet()
{
    LedInputs in;
    memset(&in, 0, sizeof(in));
    return in;
}

static bool same(RgbColor a, RgbColor b)
{
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

TEST(healthy_system_breathes_green)
{
    LedState s[LED_COUNT];
    LedInputs in = quiet();
    led_compute(in, s);
    CHECK(same(s[LED_IDX_SYSTEM].color, LED_COLOR_GREEN));
    CHECK(s[LED_IDX_SYSTEM].pattern == PAT_BREATHE);
}

TEST(warnings_show_amber_and_faults_show_red)
{
    LedState s[LED_COUNT];
    LedInputs in = quiet();
    in.heap_warn = true;
    led_compute(in, s);
    CHECK(same(s[LED_IDX_SYSTEM].color, LED_COLOR_AMBER) && s[LED_IDX_SYSTEM].pattern == PAT_BLINK_SLOW);
    in = quiet();
    in.sd_warn = true;
    led_compute(in, s);
    CHECK(same(s[LED_IDX_SYSTEM].color, LED_COLOR_AMBER));
    in = quiet();
    in.battery_low = true;
    led_compute(in, s);
    CHECK(same(s[LED_IDX_SYSTEM].color, LED_COLOR_AMBER));
    in = quiet();
    in.any_fault = true;
    in.heap_warn = true;                                         // a fault outranks a warning
    led_compute(in, s);
    CHECK(same(s[LED_IDX_SYSTEM].color, LED_COLOR_RED) && s[LED_IDX_SYSTEM].pattern == PAT_SOLID);
    in = quiet();
    in.actuator_fault = true;
    led_compute(in, s);
    CHECK(same(s[LED_IDX_SYSTEM].color, LED_COLOR_RED));
}

TEST(link_led_colour_counts_live_nodes)
{
    LedState s[LED_COUNT];
    LedInputs in = quiet();
    in.wifi_up = true;
    in.node_a_alive = in.node_c_alive = in.node_a_seen = in.node_c_seen = true;
    led_compute(in, s);
    CHECK(same(s[LED_IDX_LINKS].color, LED_COLOR_BLUE) && s[LED_IDX_LINKS].pattern == PAT_SOLID);

    in.node_c_alive = false;                                     // only Node A alive
    led_compute(in, s);
    CHECK(same(s[LED_IDX_LINKS].color, LED_COLOR_CYAN) && s[LED_IDX_LINKS].pattern == PAT_SOLID);
    in.node_c_alive = true;
    in.node_a_alive = false;                                     // only Node C alive
    led_compute(in, s);
    CHECK(same(s[LED_IDX_LINKS].color, LED_COLOR_CYAN));

    in.node_c_alive = false;                                     // both seen before, both stale
    led_compute(in, s);
    CHECK(same(s[LED_IDX_LINKS].color, LED_COLOR_RED) && s[LED_IDX_LINKS].pattern == PAT_BLINK_SLOW);

    in = quiet();
    in.wifi_up = true;                                           // nothing heard since boot
    led_compute(in, s);
    CHECK(same(s[LED_IDX_LINKS].color, LED_COLOR_OFF) && s[LED_IDX_LINKS].pattern == PAT_OFF);
}

TEST(wifi_down_turns_a_solid_link_led_into_a_slow_blink)
{
    LedState s[LED_COUNT];
    LedInputs in = quiet();
    in.node_a_alive = in.node_c_alive = in.node_a_seen = in.node_c_seen = true;
    in.wifi_up = false;
    led_compute(in, s);
    CHECK(same(s[LED_IDX_LINKS].color, LED_COLOR_BLUE) && s[LED_IDX_LINKS].pattern == PAT_BLINK_SLOW);
    in.node_c_alive = false;
    led_compute(in, s);
    CHECK(same(s[LED_IDX_LINKS].color, LED_COLOR_CYAN) && s[LED_IDX_LINKS].pattern == PAT_BLINK_SLOW);
}

TEST(pump_led_priority_fault_then_running_then_stop_then_off)
{
    LedState s[LED_COUNT];
    LedInputs in = quiet();
    led_compute(in, s);
    CHECK(same(s[LED_IDX_PUMP].color, LED_COLOR_OFF) && s[LED_IDX_PUMP].pattern == PAT_OFF);

    in.manual_stop = true;
    led_compute(in, s);
    CHECK(same(s[LED_IDX_PUMP].color, LED_COLOR_AMBER) && s[LED_IDX_PUMP].pattern == PAT_BLINK_SLOW);

    in.pump_running = true;                                      // running outranks a latched stop display
    led_compute(in, s);
    CHECK(same(s[LED_IDX_PUMP].color, LED_COLOR_TEAL) && s[LED_IDX_PUMP].pattern == PAT_BLINK_FAST);

    in.actuator_fault = true;                                    // a hardware fault outranks everything
    led_compute(in, s);
    CHECK(same(s[LED_IDX_PUMP].color, LED_COLOR_RED) && s[LED_IDX_PUMP].pattern == PAT_BLINK_FAST);
}

TEST(each_led_is_independent)
{
    LedState s[LED_COUNT];
    LedInputs in = quiet();
    in.any_fault = true;
    in.pump_running = true;
    in.node_a_alive = in.node_a_seen = true;
    led_compute(in, s);
    CHECK(same(s[LED_IDX_SYSTEM].color, LED_COLOR_RED));
    CHECK(same(s[LED_IDX_LINKS].color, LED_COLOR_CYAN));
    CHECK(same(s[LED_IDX_PUMP].color, LED_COLOR_TEAL));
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
    CHECK_EQ(led_pattern_level(PAT_BLINK_SLOW, 0), led_pattern_level(PAT_BLINK_SLOW, 20));   // periodic
    CHECK_EQ(led_pattern_level(PAT_BLINK_FAST, 3), led_pattern_level(PAT_BLINK_FAST, 3 + 5 * 1000));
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
        CHECK_EQ(led_pattern_level(PAT_BREATHE, t), 0);          // the dark half of the cycle
    }
    CHECK_EQ(led_pattern_level(PAT_BREATHE, 5), led_pattern_level(PAT_BREATHE, 65));     // 60-tick period
    CHECK(led_pattern_level((LedPattern)200, 3) == 0);                                   // unknown pattern is dark
}

TEST(duty_scales_colour_components_by_brightness)
{
    CHECK_EQ(led_channel_duty(255, LED_PWM_MAX, false), LED_PWM_MAX);
    CHECK_EQ(led_channel_duty(0, LED_PWM_MAX, false), 0);
    CHECK_EQ(led_channel_duty(255, 0, false), 0);
    CHECK_EQ(led_channel_duty(128, LED_PWM_MAX, false), (128u * LED_PWM_MAX) / 255u);   // half colour
    CHECK_EQ(led_channel_duty(255, 2048, false), 2048);
    CHECK(led_channel_duty(255, 9999, false) == LED_PWM_MAX);                           // out-of-range level clamps
}

TEST(common_anode_inverts_every_duty_including_dark)
{
    CHECK_EQ(led_channel_duty(255, LED_PWM_MAX, true), 0);          // full colour = pin held LOW
    CHECK_EQ(led_channel_duty(0, LED_PWM_MAX, true), LED_PWM_MAX);  // component 0 = dark = pin HIGH
    CHECK_EQ(led_channel_duty(255, 0, true), LED_PWM_MAX);          // pattern "off" = dark = pin HIGH
    for (int c = 0; c <= 255; c += 5) {
        for (uint16_t level = 0; level <= LED_PWM_MAX; level += 273) {
            CHECK_EQ(led_channel_duty((uint8_t)c, level, true) + led_channel_duty((uint8_t)c, level, false),
                     LED_PWM_MAX);                                   // exact mirror images
        }
    }
}

TEST(every_colour_uses_only_the_expected_channels)
{
    CHECK_EQ(LED_COLOR_AMBER.b, 0);                                  // amber must not light blue
    CHECK_EQ(LED_COLOR_TEAL.r, 0);
    CHECK_EQ(LED_COLOR_CYAN.r, 0);
    CHECK_EQ(LED_COLOR_RED.g + LED_COLOR_RED.b, 0);
    CHECK_EQ(LED_COLOR_GREEN.r + LED_COLOR_GREEN.b, 0);
    CHECK_EQ(LED_COLOR_BLUE.r + LED_COLOR_BLUE.g, 0);
}

int main()
{
    RUN(healthy_system_breathes_green);
    RUN(warnings_show_amber_and_faults_show_red);
    RUN(link_led_colour_counts_live_nodes);
    RUN(wifi_down_turns_a_solid_link_led_into_a_slow_blink);
    RUN(pump_led_priority_fault_then_running_then_stop_then_off);
    RUN(each_led_is_independent);
    RUN(pattern_timing_matches_the_documented_rates);
    RUN(breathing_ramps_up_then_rests_dark_and_stays_in_range);
    RUN(duty_scales_colour_components_by_brightness);
    RUN(common_anode_inverts_every_duty_including_dark);
    RUN(every_colour_uses_only_the_expected_channels);
    return TEST_SUMMARY();
}
