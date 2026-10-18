#pragma once

#include <stdint.h>

// ═══════════════════════════════════════════════════════════════════════════
// led_logic - what the three RGB status LEDs show, and how that becomes PWM.
//
// Pure logic (no Arduino, I2C or FreeRTOS includes) so every rule is unit-tested on a PC.
// led_task.cpp gathers the inputs and writes the PCA9685; everything else lives here.
//
//   LED 0  SYSTEM    green breathing = healthy      amber slow blink = warning
//                    red solid       = fault
//   LED 1  LINKS     blue = Node A and Node C both heard recently
//                    cyan = exactly one of them    red slow blink = both heard before but stale
//                    off  = nothing heard since boot
//                    a SLOW BLINK instead of solid means WiFi is down
//   LED 2  PUMP      teal fast blink  = pump running     amber slow blink = operator stop latched
//                    red fast blink   = Node C reports an actuator hardware fault
//                    off              = idle
//
// Wiring: LED n uses PCA9685 channels 3n (red), 3n+1 (green), 3n+2 (blue).
// ═══════════════════════════════════════════════════════════════════════════

#define LED_COUNT            3
#define LED_CHANNELS_PER_LED 3

enum LedIndex : uint8_t { LED_IDX_SYSTEM = 0, LED_IDX_LINKS = 1, LED_IDX_PUMP = 2 };

enum LedPattern : uint8_t {
    PAT_OFF        = 0,
    PAT_SOLID      = 1,
    PAT_DIM        = 2,
    PAT_BLINK_SLOW = 3,  // 1 Hz: 600 ms on / 400 ms off
    PAT_BLINK_FAST = 4,  // 4 Hz: 100 ms on / 150 ms off
    PAT_BREATHE    = 5   // 3 s cycle, half of it fully off
};

struct RgbColor {
    uint8_t r;
    uint8_t g;
    uint8_t b;
};

struct LedState {
    RgbColor color;
    LedPattern pattern;
};

// Everything the colour rules need. Filled by led_task from the health snapshot.
struct LedInputs {
    bool any_fault;       // global_health_flag != 0
    bool actuator_fault;  // Node C reports a hardware fault (welded relay, leaking valve...)
    bool heap_warn;
    bool sd_warn;
    bool battery_low;  // Node C battery gate closed
    bool wifi_up;
    bool node_a_alive;
    bool node_c_alive;
    bool node_a_seen;  // heard at least once since boot
    bool node_c_seen;
    bool pump_running;
    bool manual_stop;  // operator emergency stop is latched
};

#define LED_TICK_MS       50    // one engine tick; patterns are defined in ticks
#define LED_PWM_MAX       4095  // PCA9685 12-bit full scale
#define LED_PWM_DIM_LEVEL 512

extern const RgbColor LED_COLOR_OFF;
extern const RgbColor LED_COLOR_GREEN;
extern const RgbColor LED_COLOR_AMBER;
extern const RgbColor LED_COLOR_RED;
extern const RgbColor LED_COLOR_BLUE;
extern const RgbColor LED_COLOR_CYAN;
extern const RgbColor LED_COLOR_TEAL;

// Decide colour and pattern for all three LEDs.
void led_compute(const LedInputs &in, LedState out[LED_COUNT]);

// Brightness (0..LED_PWM_MAX) of a pattern at the given engine tick.
uint16_t led_pattern_level(LedPattern pattern, uint32_t tick);

// PWM duty for one colour component (0..255) at a pattern level (0..LED_PWM_MAX).
// Common-anode LEDs light when the pin goes LOW, so the duty is inverted for them.
uint16_t led_channel_duty(uint8_t component, uint16_t level, bool common_anode);
