/**
 * @file    led_task.cpp
 * @brief   AgroSmart Node B - three RGB status LEDs on a PCA9685 (driver task)
 *
 * Hardware:
 *   PCA9685 at 0x40 on I2C-1 (Wire1: SDA = GPIO 33, SCL = GPIO 32), 1 kHz, 12-bit.
 *   Three RGB LEDs on channels 0-8: LED n uses 3n (red), 3n+1 (green), 3n+2 (blue).
 *
 * What the LEDs show, and how a colour/pattern becomes PWM, is decided by led_logic.cpp (pure
 * logic, unit-tested on a PC). This file only gathers the inputs and writes the chip:
 *   * once every LED_HEALTH_POLL_MS it snapshots the system health and recomputes the colours;
 *   * every LED_UPDATE_PERIOD_MS it advances the patterns and, only if a duty changed, sends all
 *     nine channels in ONE I2C transaction (the chip auto-increments the register address).
 *
 * Polarity: LED_COMMON_ANODE (config.h) selects common-anode wiring. Such LEDs light when the pin
 * goes LOW, so every duty is inverted and the "dark" state is full-on. Find out which you have
 * with the bring-up sketch (AgroSmart_BringUp_NodeB, key 'l' then 'i').
 *
 * Failure handling: if the PCA9685 does not answer at boot the task retries every 5 s instead of
 * ending; if it disappears at run time (I2C glitch) it is re-initialised.
 */

#include <Arduino.h>
#include <Wire.h>
#include <string.h>

#include "led_task.h"
#include "led_logic.h"
#include "config.h"
#include "pins.h"
#include "health_task.h"
#include "manual_stop.h"
#include "queues.h"
#include "sync.h"
#include "enums.h"
#include "structs.h"
#include "tasks.h"
#include "logger.h"

#ifndef LED_COMMON_ANODE
#define LED_COMMON_ANODE 0
#endif

static_assert(LED_UPDATE_PERIOD_MS == LED_TICK_MS, "led_logic patterns are defined in 50 ms ticks");

// PCA9685 registers
#define PCA_MODE1         0x00
#define PCA_MODE2         0x01
#define PCA_PRESCALE      0xFE
#define PCA_LED0_ON_L     0x06  // 4 bytes per channel: ON_L, ON_H, OFF_L, OFF_H
#define PCA_MODE1_SLEEP   0x10
#define PCA_MODE1_AI      0x20  // register address auto-increment
#define PCA_MODE1_RESTART 0x80
#define PCA_MODE2_TOTEM   0x04  // push-pull outputs
#define PCA_FULL_BIT      0x10  // bit 4 of ON_H / OFF_H: channel fully on / fully off

#define LED_TOTAL_CHANNELS (LED_COUNT * LED_CHANNELS_PER_LED)

// ─────────────────────────────────────────────────────────────────────────────
// PCA9685 access (every call takes the I2C-1 mutex shared with the rain gauge)
// ─────────────────────────────────────────────────────────────────────────────
static void pcaWrite(uint8_t reg, uint8_t val)
{
    if (!lockI2C1(50)) return;
    Wire1.beginTransmission(LED_PCA9685_ADDR);
    Wire1.write(reg);
    Wire1.write(val);
    Wire1.endTransmission();
    unlockI2C1();
}

// Returns 0xFF if the chip does not answer (the chip's own MODE1 is never 0xFF after init).
static uint8_t pcaRead(uint8_t reg)
{
    if (!lockI2C1(50)) return 0x00;  // bus busy: do not report a fault
    Wire1.beginTransmission(LED_PCA9685_ADDR);
    Wire1.write(reg);
    Wire1.endTransmission(false);
    Wire1.requestFrom((uint8_t)LED_PCA9685_ADDR, (uint8_t)1);
    uint8_t val = Wire1.available() ? Wire1.read() : 0xFF;
    unlockI2C1();
    return val;
}

// Write all nine channels in one transaction. Returns false if the chip did not acknowledge.
static bool pcaWriteAll(const uint16_t duty[LED_TOTAL_CHANNELS])
{
    if (!lockI2C1(50)) return false;
    Wire1.beginTransmission(LED_PCA9685_ADDR);
    Wire1.write((uint8_t)PCA_LED0_ON_L);
    for (int ch = 0; ch < LED_TOTAL_CHANNELS; ch++) {
        const uint16_t d = duty[ch];
        if (d >= LED_PWM_MAX) {  // fully on
            Wire1.write((uint8_t)0x00);
            Wire1.write((uint8_t)PCA_FULL_BIT);
            Wire1.write((uint8_t)0x00);
            Wire1.write((uint8_t)0x00);
        } else if (d == 0) {  // fully off
            Wire1.write((uint8_t)0x00);
            Wire1.write((uint8_t)0x00);
            Wire1.write((uint8_t)0x00);
            Wire1.write((uint8_t)PCA_FULL_BIT);
        } else {  // PWM: on at count 0, off at count `d`
            Wire1.write((uint8_t)0x00);
            Wire1.write((uint8_t)0x00);
            Wire1.write((uint8_t)(d & 0xFF));
            Wire1.write((uint8_t)(d >> 8));
        }
    }
    bool ok = (Wire1.endTransmission() == 0);
    unlockI2C1();
    return ok;
}

// Every LED dark. For common-anode LEDs "dark" means the pin is HIGH, i.e. the inverted duty.
static bool pcaAllDark()
{
    uint16_t duty[LED_TOTAL_CHANNELS];
    const uint16_t dark = led_channel_duty(0, 0, LED_COMMON_ANODE != 0);
    for (int ch = 0; ch < LED_TOTAL_CHANNELS; ch++) duty[ch] = dark;
    return pcaWriteAll(duty);
}

// Bring the chip up at ~1 kHz. Returns true if it acknowledged on I2C.
static bool pcaInit()
{
    if (!lockI2C1(200)) return false;
    Wire1.beginTransmission(LED_PCA9685_ADDR);
    bool present = (Wire1.endTransmission() == 0);
    unlockI2C1();
    if (!present) return false;

    pcaWrite(PCA_MODE1, PCA_MODE1_SLEEP | PCA_MODE1_AI);  // sleep: the prescaler can only change asleep
    pcaWrite(PCA_PRESCALE, 5);                            // round(25 MHz / (4096 x 1000 Hz)) - 1 = 5
    pcaWrite(PCA_MODE2, PCA_MODE2_TOTEM);
    pcaWrite(PCA_MODE1, PCA_MODE1_AI);  // wake
    delayMicroseconds(500);
    pcaWrite(PCA_MODE1, PCA_MODE1_RESTART | PCA_MODE1_AI);
    return pcaAllDark();
}

// ─────────────────────────────────────────────────────────────────────────────
// Health snapshot -> LED inputs
// ─────────────────────────────────────────────────────────────────────────────
static LedInputs gatherInputs(const SystemHealthState &h)
{
    LedInputs in;
    memset(&in, 0, sizeof(in));
    in.any_fault = (h.global_health_flag != 0);
    // nodec_status_flag is a NodeCStatus VALUE, not a bit mask: compare for equality.
    in.actuator_fault = h.node_c_alive && (h.nodec_status_flag == NODEC_HARDWARE_FAULT);
    in.heap_warn      = (h.heap_severity >= HEAP_WARN);
    in.sd_warn        = h.sd_storage_critical;
    in.battery_low    = h.nodec_seen && !h.nodec_battery_ok;
    in.wifi_up        = h.wifi_ok;
    in.node_a_alive   = h.node_a_alive;
    in.node_c_alive   = h.node_c_alive;
    in.node_a_seen    = (h.node_a_last_seen_ms != 0);
    in.node_c_seen    = h.nodec_seen;
    in.pump_running   = h.node_c_alive && (h.nodec_status_flag == NODEC_PUMP_RUNNING);
    in.manual_stop    = manualStopActive((uint32_t)millis());
    return in;
}

static void logLedFault(const char *msg)
{
    SystemEventLog entry;
    memset(&entry, 0, sizeof(entry));
    entry.severity     = ERR_LEVEL_2_OPERATIONAL;
    entry.boot_time_ms = (uint32_t)millis();
    strncpy(entry.source, "LED_TASK", sizeof(entry.source) - 1);
    strncpy(entry.message, msg, sizeof(entry.message) - 1);
    pushLog(entry);
}

// ─────────────────────────────────────────────────────────────────────────────
// vLedTask
// ─────────────────────────────────────────────────────────────────────────────
void vLedTask(void *pvParameters)
{
    (void)pvParameters;

    LOG_INFO("LED", "Task starting: PCA9685 on Wire1 (SDA=%d SCL=%d), 3 RGB LEDs, %s polarity", I2C1_SDA_PIN,
             I2C1_SCL_PIN, LED_COMMON_ANODE ? "common-anode" : "common-cathode");
    // Wire1 is begun once, centrally, in setup() - not here.

    bool pcaReady = false;
    for (uint32_t attempt = 1; !pcaReady; attempt++) {
        pcaReady = pcaInit();
        if (!pcaReady) {
            // First failure and then about once a minute: enough to notice, not enough to bury other messages
            // or fill the log queues.
            if (attempt == 1 || attempt % LED_INIT_LOG_EVERY == 0) {
                LOG_WARN("LED", "PCA9685 not found (attempt %lu) - retrying every 5 s. Check I2C-1 wiring.",
                         (unsigned long)attempt);
                logLedFault("PCA9685 init failed - I2C-1 fault");
            }
            healthPing(HTASK_LED);
            vTaskDelay(pdMS_TO_TICKS(5000));
        }
    }
    LOG_INFO("LED", "PCA9685 online. Status LEDs active.");

    LedState state[LED_COUNT];
    memset(state, 0, sizeof(state));  // all PAT_OFF until the first health poll
    uint16_t lastDuty[LED_TOTAL_CHANNELS];
    memset(lastDuty, 0xFF, sizeof(lastDuty));  // impossible values: the first pass always writes

    uint32_t tick       = 0;
    uint32_t lastPollMs = 0;
    bool firstPoll      = true;

    for (;;) {
        healthPing(HTASK_LED);
        const uint32_t now = millis();

        if (firstPoll || (now - lastPollMs) >= LED_HEALTH_POLL_MS) {
            firstPoll  = false;
            lastPollMs = now;
            led_compute(gatherInputs(getSystemHealth()), state);

            if (pcaRead(PCA_MODE1) == 0xFF) {  // chip vanished mid-run
                LOG_WARN("LED", "PCA9685 lost - re-initialising");
                if (!pcaInit()) {
                    vTaskDelay(pdMS_TO_TICKS(LED_UPDATE_PERIOD_MS));
                    continue;
                }
                memset(lastDuty, 0xFF, sizeof(lastDuty));  // force a full refresh
            }
        }

        uint16_t duty[LED_TOTAL_CHANNELS];
        for (int led = 0; led < LED_COUNT; led++) {
            const uint16_t level = led_pattern_level(state[led].pattern, tick);
            duty[led * 3 + 0]    = led_channel_duty(state[led].color.r, level, LED_COMMON_ANODE != 0);
            duty[led * 3 + 1]    = led_channel_duty(state[led].color.g, level, LED_COMMON_ANODE != 0);
            duty[led * 3 + 2]    = led_channel_duty(state[led].color.b, level, LED_COMMON_ANODE != 0);
        }
        if (memcmp(duty, lastDuty, sizeof(duty)) != 0) {
            if (pcaWriteAll(duty)) memcpy(lastDuty, duty, sizeof(duty));
            // on failure lastDuty is left stale, so the write is simply retried next tick
        }

        tick++;
        vTaskDelay(pdMS_TO_TICKS(LED_UPDATE_PERIOD_MS));
    }
}
