/**
 * AgroSmart_NodeA.ino  —  Production Firmware v2.0
 */

#include <Arduino.h>
#include <string.h>
#include <math.h>
#include <esp_task_wdt.h>
#include <esp_err.h>
#include <esp_random.h>
#include "config.h"
#include "structs.h"
#include "pins.h"
#include "leds.h"
#include "modbus_core.h"
#include "lora_comms.h"
#include "gps_core.h"
#include "diagnostics.h"

// ═══════════════════════════════════════════════════════════════════════════
// State
// ═══════════════════════════════════════════════════════════════════════════

static uint32_t g_recordSeq  = 0;
static uint32_t g_lastTxMs   = 0;
static uint32_t g_txIntervalMs = TX_INTERVAL_MS;   // this cycle's randomised interval
static uint32_t nextTxInterval();
static uint32_t g_lastHbMs   = 0;
static uint32_t g_bootMs     = 0;

// A transmit failure cannot be reported inside the packet that failed, so it is
// carried into the NEXT record as HEALTH_NODEA_COMM_FAULT (Node B then sees that the
// link was unreliable even though this packet arrived).
static bool     g_lastTxFailed = false;

// ═══════════════════════════════════════════════════════════════════════════
// Main Sensor + TX Cycle
// ═══════════════════════════════════════════════════════════════════════════

static void runCycle() {
    Serial.println("────────────────────────────────────────────────────────────");
    Serial.printf("[CYCLE] #%lu  uptime=%lus\n",
                  ++g_recordSeq, (millis() - g_bootMs) / 1000UL);

    MasterSensorRecord r;
    memset(&r, 0, sizeof(r));

    r.boot_time_ms    = g_bootMs;
    r.timestamp_epoch = 0;
    r.timestamp_valid = 0;
    r.record_sequence = g_recordSeq;
    r.health_flag     = HEALTH_OK;
    if (g_lastTxFailed) r.health_flag |= HEALTH_NODEA_COMM_FAULT;
    r.gps_valid       = 0;
    r.latitude        = 0.0f;
    r.longitude       = 0.0f;
    r.air_temp        = NAN;
    r.humidity        = NAN;
    r.pressure        = NAN;
    r.rainfall        = NAN;

    snprintf(r.record_id, sizeof(r.record_id), "NA_%08lX_%04lX",
             (unsigned long)millis(), (unsigned long)g_recordSeq);

    // ── 1. Read soil sensor ───────────────────────────────────────────────
    ledSet(PIN_LED_YELLOW, true);
    bool soilOk = readSoilSensor(r);
    ledSet(PIN_LED_YELLOW, false);

    if (soilOk) {
        ledSet(PIN_LED_GREEN, true);
        ledSet(PIN_LED_RED,   false);
    } else {
        ledSet(PIN_LED_GREEN, false);
        ledSet(PIN_LED_RED,   true);
    }

    // ── 1b. GPS position + UTC time (non-blocking; failure is informational) ──
    gpsApply(r);
    {
        GpsStatus g = gpsGetStatus();
        if (g.fixValid) {
            Serial.printf("[GPS]   FIX  lat=%.6f lon=%.6f  sats=%u hdop=%.1f  time=%s\n",
                          r.latitude, r.longitude, g.satellites, g.hdop,
                          r.timestamp_valid ? "GPS" : "none");
        } else if (g.charsSeen == 0) {
            Serial.println("[GPS]   NO DATA from module — check wiring/baud/power");
        } else {
            Serial.printf("[GPS]   searching... sats=%u  NMEA ok=%lu bad=%lu\n",
                          g.satellites, (unsigned long)g.sentencesOk,
                          (unsigned long)g.sentencesBad);
        }
    }

    // ── 2. Transmit ───────────────────────────────────────────────────────
    bool txOk = false;
    if (loraIsReady()) {
        ledSet(PIN_LED_YELLOW, true);
        txOk = transmitPacket(r);
        ledSet(PIN_LED_YELLOW, false);

        if (!txOk) {
            ledShowFault(!soilOk, true);
        }
    } else {
        Serial.println("[LORA]  Not ready — skipping TX");
    }
    g_lastTxFailed = !txOk;

    Serial.printf("[CYCLE] Done  health=0x%02X  soil=%s  tx=%s\n",
                  r.health_flag,
                  soilOk ? "OK"    : "FAULT",
                  txOk   ? "OK"    : "FAULT");
}

// ═══════════════════════════════════════════════════════════════════════════
// Start-up helpers
// ═══════════════════════════════════════════════════════════════════════════

// Radio bring-up with bounded retries. A transient failure at power-on (supply
// still settling, SPI glitch) must not leave an unattended field node dead.
static bool startRadioWithRetry() {
    for (uint8_t attempt = 1; attempt <= LORA_INIT_RETRIES; attempt++) {
        if (initLora()) return true;
        Serial.printf("[INIT]  LoRa init failed (attempt %u/%u)\n",
                      (unsigned)attempt, (unsigned)LORA_INIT_RETRIES);
        ledAllOff();
        ledSet(PIN_LED_RED, true);
        delay(LORA_INIT_RETRY_MS);
    }
    return false;
}

// Hardware watchdog: if loop() ever stops completing passes (hang, EMI, bug) the
// chip reboots instead of sitting silent in the field.
static void armWatchdog() {
    const esp_task_wdt_config_t cfg = {
        .timeout_ms     = (uint32_t)WDT_TIMEOUT_MS,
        .idle_core_mask = 0,        // watch loop() only, not the idle tasks
        .trigger_panic  = true      // panic + reboot on timeout
    };
    // The Arduino core may already have created the task watchdog: reconfigure it
    // in that case, otherwise initialise it.
    esp_err_t err = esp_task_wdt_reconfigure(&cfg);
    if (err == ESP_ERR_INVALID_STATE) err = esp_task_wdt_init(&cfg);
    if (err == ESP_OK) err = esp_task_wdt_add(NULL);
    if (err == ESP_OK) {
        Serial.printf("[INIT]  Watchdog armed: %lu ms\n", (unsigned long)WDT_TIMEOUT_MS);
    } else {
        Serial.printf("[INIT]  WARN: watchdog NOT armed (%s)\n", esp_err_to_name(err));
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// Setup
// ═══════════════════════════════════════════════════════════════════════════

void setup() {
    Serial.begin(115200);
    while (!Serial && millis() < 3000);
    g_bootMs = millis();
    initDiagnostics();   // reset reason + persistent reboot counter

    Serial.println("\n══════════════════════════════════════════");
    Serial.println("   Agrosmart Node A  —  Firmware v2.0");
    Serial.println("══════════════════════════════════════════");

    // ── Subsystems ─────────────────────────────────────────────────────────
    ledInit();
    ledBootRipple();
    initModbus();
    initGps();

    if (!startRadioWithRetry()) {
        // Show the fault, wait, then reboot and try again rather than halting forever.
        Serial.printf("[INIT]  LoRa unavailable - rebooting in %lu s\n",
                      (unsigned long)(LORA_FAIL_REBOOT_MS / 1000UL));
        ledAllOff();
        ledSet(PIN_LED_RED, true);
        delay(LORA_FAIL_REBOOT_MS);
        ESP.restart();
    }

    Serial.printf("[INIT]  Cycle interval: %lu s\n\n", TX_INTERVAL_MS / 1000UL);
    armWatchdog();   // after all blocking init, before the first cycle

    // First cycle immediately on boot
    runCycle();
    g_lastTxMs = millis();
    g_lastHbMs = millis();
    g_txIntervalMs = nextTxInterval();
}

// Next cycle length: TX_INTERVAL_MS +/- TX_JITTER_MS, from the hardware random generator.
static uint32_t nextTxInterval() {
    return TX_INTERVAL_MS - TX_JITTER_MS + (esp_random() % (2UL * TX_JITTER_MS + 1UL));
}

// ═══════════════════════════════════════════════════════════════════════════
// Loop
// ═══════════════════════════════════════════════════════════════════════════

void loop() {
    uint32_t now = millis();

    // White heartbeat pulse every 30 s — confirms system is alive between TX cycles
    if (now - g_lastHbMs >= HEARTBEAT_INTERVAL_MS) {
        g_lastHbMs = now;
        ledPulse(PIN_LED_WHITE, 80);
    }

    // Main cycle
    if (now - g_lastTxMs >= g_txIntervalMs) {
        g_lastTxMs = now;
        g_txIntervalMs = nextTxInterval();
        runCycle();
    }

    gpsPoll();   // keep draining NMEA between cycles
    esp_task_wdt_reset();   // loop() is alive
    delay(20);
}
