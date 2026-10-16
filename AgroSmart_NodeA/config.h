#pragma once

#include <stdint.h>

// ═══════════════════════════════════════════════════════════════════════════
// PROTOCOL CONSTANTS
// LORA_MAGIC_BYTE / LORA_PROTOCOL_VERSION / NODE_A_ADDRESS / NODE_B_ADDRESS /
// PACKET_SENSOR_DATA now come from lora_protocol.h / enums.h (shared,
// byte-identical copies of Node B's files) instead of being redefined here —
// a local copy of these values could silently drift from Node B's.
// ═══════════════════════════════════════════════════════════════════════════

// Referenced by lora_protocol.h's LoRaHeader.flags field — kept here (not
// in lora_protocol.h) to match Node B's exact layout, so both sides define
// it in the same place.
#define FLAG_ACK_REQUIRED      0x01

// ═══════════════════════════════════════════════════════════════════════════
// LoRa RF Configuration
// MUST match Node B's config.h exactly — different sync word or radio
// params means the two radios never see each other's packets at all,
// with no error on either side to tell you why.
// ═══════════════════════════════════════════════════════════════════════════
#define LORA_FREQ_HZ           433E6
#define LORA_SF                9
#define LORA_SIGNAL_BANDWIDTH  125000UL
#define LORA_CODING_RATE       5
#define LORA_SYNC_WORD         0x12
#define LORA_PREAMBLE_LENGTH   8
#define LORA_TX_POWER_DBM      17

// ═══════════════════════════════════════════════════════════════════════════
// SRIJAN link security (AES-128-GCM). 0 = the original plaintext + CRC16 frames,
// 1 = authenticated encryption. Switch ALL THREE nodes together, and generate keys first:
//     python tools/gen_srijan_keys.py
// A node with SRIJAN on cannot talk to one with it off.
// ═══════════════════════════════════════════════════════════════════════════
#ifndef SRIJAN_ENABLED
#define SRIJAN_ENABLED         0
#endif

// RS-485 Modbus
#define SENSOR_MODBUS_ADDR     0x01
#define RS485_BAUD             4800
#define MODBUS_TIMEOUT_MS      500

// GPS (NEO-6M / NEO-M8N default is 9600 baud, 1 Hz NMEA)
#define GPS_BAUD               9600
#define GPS_FIX_MAX_AGE_MS     5000UL      // position older than this = no live fix
#define GPS_TIME_MAX_AGE_MS    3600000UL   // free-run on millis() up to 1 h after last GPS time

// Stuck-probe detection: all 7 soil values identical for this many consecutive
// repeats (60 s cycle -> 31 identical readings, about 30 minutes) = stale probe.
#define SOIL_STALE_REPEATS     30

// Radio start-up: retry, then reboot instead of halting forever.
#define LORA_INIT_RETRIES      5
#define LORA_INIT_RETRY_MS     2000UL
#define LORA_FAIL_REBOOT_MS    30000UL

// Hardware watchdog (loop() must complete a pass within this time).
// A full cycle (Modbus wait + LoRa TX) is about 1.5 s, so 15 s is generous.
#define WDT_TIMEOUT_MS         15000UL

// Timing
#define TX_INTERVAL_MS       60000UL   // 60 s production cycle (nominal)
// Each cycle is scheduled TX_INTERVAL_MS +/- TX_JITTER_MS. Without it, nodes powered up together
// (after a power cut) transmit in lock-step and collide on the shared channel every cycle until
// their clocks drift apart, which takes hours.
#define TX_JITTER_MS          5000UL
#define HEARTBEAT_INTERVAL_MS  30000UL   // white pulse every 30 s

// Health flag bits — HEALTH_OK / HEALTH_NODEA_SOIL_FAULT / HEALTH_NODEA_COMM_FAULT
// now come from enums.h (shared with Node B) instead of a locally-named copy.
