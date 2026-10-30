#pragma once

#include <stdint.h>

// ═══════════════════════════════════════════════════════════════════════════
// led_logic - what the five status LEDs show, and how that becomes PWM.
//
// Pure logic (no Arduino, I2C or FreeRTOS includes) so every rule is unit-tested on a PC.
// led_task.cpp gathers the inputs and writes the PCA9685; everything else lives here.
//
// Five single-colour LEDs, one set: green, red, blue, white, yellow. Each LED belongs to one
// thing and is labelled on the panel; its PATTERN carries the state. Colour meanings follow
// the usual industrial convention (IEC 60073): green normal, red fault, yellow attention.
//
//   GREEN   NODE B   breathing    healthy, WiFi up
//           (this    double blink healthy, WiFi down
//           unit)    slow blink   warning: low heap or SD nearly full
//                    off          fault (the RED lamp is lit instead)
//   RED     FAULT    solid        Node B fault (any health fault)
//                    fast blink   Node C reports an actuator hardware fault (outranks solid)
//                    off          no fault
//   BLUE    NODE A   solid        heard recently
//                    slow blink   heard before, now stale
//                    off          nothing heard since boot
//   WHITE   NODE C   solid        heard recently, pump idle
//                    fast blink   pump running
//                    slow blink   heard before, now stale
//                    off          nothing heard since boot
//   YELLOW  ATTN     solid        operator stop latched (automatic irrigation blocked)
//                    slow blink   Node C battery gate closed (irrigation held back)
//                    off          nothing needs attention
//
// Wiring: the LED on channel n has its anode on a resistor to 5 V and its cathode on PCA9685
// channel n (sink drive), so the firmware runs with LED_COMMON_ANODE 1 (config.h).
// ═══════════════════════════════════════════════════════════════════════════

#define LED_CHANNEL_COUNT 5

// Channel order. The index is also the PCA9685 channel number.
enum LedChannel : uint8_t {
    LED_CH_NODE_B_GREEN = 0,
    LED_CH_FAULT_RED    = 1,
    LED_CH_NODE_A_BLUE  = 2,
    LED_CH_NODE_C_WHITE = 3,
    LED_CH_ATTN_YELLOW  = 4
};

enum LedPattern : uint8_t {
    PAT_OFF          = 0,
    PAT_SOLID        = 1,
    PAT_DIM          = 2,
    PAT_BLINK_SLOW   = 3,  // 1 Hz: 600 ms on / 400 ms off
    PAT_BLINK_FAST   = 4,  // 4 Hz: 100 ms on / 150 ms off
    PAT_BREATHE      = 5,  // 3 s cycle, half of it fully off
    PAT_BLINK_DOUBLE = 6   // two 100 ms flashes, then a pause; 1 s cycle
};

// Everything the rules need. Filled by led_task from the health snapshot.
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

// Decide the pattern of every LED.
void led_compute(const LedInputs &in, LedPattern out[LED_CHANNEL_COUNT]);

// Brightness (0..LED_PWM_MAX) of a pattern at the given engine tick.
uint16_t led_pattern_level(LedPattern pattern, uint32_t tick);

// PWM duty for one channel at a pattern level (0..LED_PWM_MAX).
// Sink-wired (common-anode) LEDs light when the pin goes LOW, so the duty is inverted for them.
uint16_t led_channel_duty(uint16_t level, bool common_anode);
