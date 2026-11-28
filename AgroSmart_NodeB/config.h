#pragma once
#ifndef CONFIG_H
#define CONFIG_H

// ==========================================
// Firmware Meta & Environment
// ==========================================
#define PROJECT_NAME     "AgroSmart_NodeB"
#define NODE_ROLE        "DECISION_ENGINE"
#define FIRMWARE_VERSION "1.0.0"
#define NODE_ID          "NODE_B_01"

// ⚠️ UNCOMMENT THE LINE BELOW FOR BENCH/LAB TESTING ⚠️
//#define DEVELOPMENT_MODE

// Node B <-> Node C test without Node A. Node B runs exactly as in production (real radio, real
// Node C, real BMP280 / rain gauge / SD / HMI) but makes up the Node A soil reading every
// SIM_NODE_A_INTERVAL_MS, so the decision engine sends real LoRa commands to the real Node C.
// In Node B's Serial Monitor (+ Enter): "vwc 30" sets the simulated soil moisture, "send" delivers a
// reading at once, "stop" / "irrigate" act like the display's STOP / IRRIGATE NOW buttons.
// Comment out again before deployment.
//#define SIMULATED_NODE_A
#if defined(SIMULATED_NODE_A) && defined(DEVELOPMENT_MODE)
#error "SIMULATED_NODE_A needs the real radio and Node C: leave DEVELOPMENT_MODE commented out"
#endif
#define SIM_NODE_A_INTERVAL_MS 60000UL  // same cadence as the real Node A
#define SIM_NODE_A_FIRST_MS    15000UL  // first reading this long after the radio is up
#define SIM_NODE_A_VWC         12.5f    // starting soil moisture: dry, so the first decision irrigates

// ==========================================
// System Timings & Limits
// ==========================================
#ifdef DEVELOPMENT_MODE
#define SENSOR_POLL_INTERVAL_MS  60000   // 1 min  (Fast testing)
#define HEALTH_CHECK_INTERVAL_MS 10000   // 10 sec (Fast testing)
#define WEATHER_STALE_TIMEOUT_MS 120000  // 2 min  (Fast testing)
#else
#define SENSOR_POLL_INTERVAL_MS  1800000  // 30 min (Production)
#define HEALTH_CHECK_INTERVAL_MS 60000    // 1 min  (Production)
#define WEATHER_STALE_TIMEOUT_MS 3600000  // 1 hr   (Production)
#endif

// SRIJAN link security (AES-128-GCM). 0 = original plaintext + CRC16 frames, 1 = authenticated
// encryption. Switch ALL THREE nodes together, after generating keys:
//     python tools/gen_srijan_keys.py
#ifndef SRIJAN_ENABLED
#define SRIJAN_ENABLED 0
#endif
// Stack of the LoRa task (bytes). With SRIJAN on it also runs the AES-GCM engine and writes the
// replay floor to flash (NVS), a much deeper call chain than the CRC16 path: allow extra room.
#if SRIJAN_ENABLED
#define LORA_TASK_STACK_BYTES 6144
#else
#define LORA_TASK_STACK_BYTES 4096
#endif

#define LORA_ACK_TIMEOUT_MS 5000

// Pi Pico link: unexpected bytes are summarised at this interval instead of being logged one by one.
#define PILINK_NOISE_REPORT_MS 10000

// Boot report warns when the firmware fills this share of its flash partition.
#define FLASH_WARN_PERCENT 85

// WiFi reconnect: log the first failure, then every 12th consecutive one.
#define WIFI_FAIL_LOG_EVERY 12

// Status-LED driver start-up retry: log the first miss, then every 12th (about a minute at 5 s per try).
#define LED_INIT_LOG_EVERY 12

// Radio start-up retry. The delay must stay well below the LORA watchdog silence limit (15 s).
#define LORA_INIT_RETRY_MS  10000
#define LORA_INIT_LOG_EVERY 6  // after the first message, repeat it every 6th attempt (about a minute)
#define MAX_LORA_RETRIES    3
// A command is stamped with the freshness token from Node C's latest heartbeat (srijan_challenge.h).
// Node C accepts the current and the previous token, so a token stays valid for at least two
// heartbeat periods (2 x 55 s). Refuse to send with a token older than this: Node C would reject it.
#define CHALLENGE_MAX_AGE_MS 100000UL
// Marks a feedback that lora_task made up because no ACK ever came back (never sent on the air).
#define FEEDBACK_SYNTH_NOACK_RUNTIME 0xFFFF

// ==========================================
// WiFi & Cloud
// ==========================================
// Credentials are kept out of source control. Copy secrets.h.example to
// secrets.h (ignored by git) and fill in WIFI_SSID, WIFI_PASS, SUPABASE_URL
// and SUPABASE_ANON_KEY.
#if __has_include("secrets.h")
#include "secrets.h"
#else
#error "secrets.h not found: copy secrets.h.example to secrets.h and fill in the WiFi and Supabase credentials."
#endif

// ==========================================
// Hardware Safety & Watchdog
// ==========================================
#define WATCHDOG_TIMEOUT_MS      10000
#define BATTERY_LOW_VOLTAGE      11.2
#define BATTERY_RECOVERY_VOLTAGE 11.8
#define HEAP_WARNING_THRESHOLD   32000
#define HEAP_CRITICAL_THRESHOLD  16000
#define SD_STORAGE_CRITICAL_PCT  5.0

// ==========================================
// UART Protocol Parameters
// ==========================================
#define UART_BAUD_RATE        4800
#define UART_MAGIC_BYTE       0xBB
#define UART_PROTOCOL_VERSION 0x01

// ==========================================
// LoRa RF Configuration
// ==========================================
#define LORA_FREQUENCY_HZ     433000000UL
#define LORA_TX_POWER_DBM     17
#define LORA_SPREADING_FACTOR 9
#define LORA_SIGNAL_BANDWIDTH 125000UL
#define LORA_CODING_RATE      5
#define LORA_SYNC_WORD        0x12
#define LORA_PREAMBLE_LENGTH  8
#define MAX_LORA_PACKET_SIZE  255

// ==========================================
// Protocol Flags
// ==========================================
#define FLAG_ACK_REQUIRED 0x01

// ==========================================
// Decision Engine Limits
// ==========================================
#define VWC_MEDIAN_WINDOW            5
#define ACTIVATION_MARGIN_MM         2.0f
#define MIN_VALID_VWC_PERCENT        0.0f
#define MAX_VALID_VWC_PERCENT        100.0f
#define MIN_VALID_HUMIDITY_PERCENT   0.0f
#define MAX_VALID_HUMIDITY_PERCENT   100.0f
#define MIN_VALID_TEMP_C             -40.0f
#define MAX_VALID_TEMP_C             85.0f
#define MIN_VALID_MAD_PERCENT        0.0f
#define MAX_VALID_MAD_PERCENT        100.0f
#define MIN_VALID_EFFICIENCY_PERCENT 0.0f
#define MAX_VALID_EFFICIENCY_PERCENT 100.0f
#define SECONDS_PER_DAY              86400
#define MAX_IRRIGATION_RUNTIME_SEC   2700

// Rain lock input: rainfall over the last N hours (1..24), read from the SEN0575's own rolling
// window. The sensor's plain "cumulative" value counts from its power-on and never goes down,
// so after the first few millimetres it would stop meaning anything.
#define RAIN_WINDOW_HOURS 24

// Status LEDs are five single-colour LEDs on the PCA9685. 1 = sink wiring (anode to 5 V through a
// resistor, cathode on the PCA9685 pin: the pin goes LOW to light the LED) - the planned build.
// 0 = source wiring (the pin goes HIGH, LED returns to GND). The bring-up sketch checks it (keys 'l', 'i').
#ifndef LED_COMMON_ANODE
#define LED_COMMON_ANODE 1
#endif

// Irrigation bookkeeping (see irrigation_ledger.h / manual_stop.h)
#define DAY_ROLLOVER_UTC_OFFSET_SEC 0     // shift the "new day" boundary (IST = 19800 for local midnight)
#define PUMP_RATED_LPM              4.0f  // MUST equal PUMP_FLOW_RATE_ESTIMATE_LPM in Node C config.h
#define INFLIGHT_TIMEOUT_MARGIN_SEC 600   // extra wait beyond max runtime before a command is presumed lost
#define FAULT_COOLDOWN_SEC          1800  // back-off after a failed / aborted / lost irrigation cycle
#define MANUAL_STOP_HOLD_MIN        120   // auto irrigation stays blocked this long after an operator ESTOP

#endif  // CONFIG_H
