/**
 * @file    lora_task.cpp
 * @brief   AgroSmart Node B — FreeRTOS LoRa Transceiver Task (Production)
 *
 * Radio topology:
 *   Node A → Node B : LoRaSensorPacket (PACKET_SENSOR_DATA)
 *   Node B → Node C : LoRaCommandPacket (PACKET_IRRIGATION_COMMAND)
 *   Node C → Node B : LoRaFeedbackPacket (PACKET_IRRIGATION_COMPLETE)
 *   Node C → Node B : LoRaHeartbeatPacket (PACKET_HEARTBEAT)
 *
 * Queue FMEA policies (architecture.md):
 *   sensorQueue    P1 — drop newest if full   (10 ms timeout on send)
 *   commandQueue   P0 — never block receiver  (0 ms peek/receive)
 *   feedbackQueue  P0 — never drop            (portMAX_DELAY on send)
 *   heartbeatQueue P2 — fire-and-forget       (0 ms timeout on send)
 *
 * Environment injection:
 *   After CRC-validating a Node A packet, injectEnvironmentData() stamps
 *   local BMP280 + SEN0575 readings into the MasterSensorRecord BEFORE
 *   it enters sensorQueue. NAN readings set the appropriate Node B
 *   health_flag bits without discarding the soil telemetry.
 *
 * SPI mutex:
 *   lockSPI() / unlockSPI() (sync.h) are held around every LoRa call
 *   to prevent conflicts with the SD card task on the shared SPI bus.
 */

#include <Arduino.h>
#include <LoRa.h>
#include <string.h>
#include <math.h>
#include <esp_system.h>

#include "config.h"
#include "pins.h"
#include "queues.h"
#include "sync.h"
#include "enums.h"
#include "structs.h"
#include "lora_protocol.h"
#include "environment_task.h"
#include "tasks.h"
#include "health_task.h"
#include "logger.h"
#include "ack_tracker.h"
#include <srijan_challenge.h>
#ifdef SIMULATED_NODE_A
#include "uart_protocol.h"  // PILINK_CMD_* for the Serial Monitor test commands
#endif

#if SRIJAN_ENABLED
#include <srijan_esp32.h>
#if __has_include("srijan_keys.h")
#include "srijan_keys.h"
#else
#error "SRIJAN_ENABLED is 1 but srijan_keys.h is missing: run python tools/gen_srijan_keys.py"
#endif
static_assert(NODE_A_ADDRESS == SRIJAN_NODE_A && NODE_B_ADDRESS == SRIJAN_NODE_B && NODE_C_ADDRESS == SRIJAN_NODE_C,
              "SRIJAN node addresses must equal lora_protocol.h");
static_assert(sizeof(MasterSensorRecord) <= SRIJAN_MAX_PAYLOAD && sizeof(NodeCCommand) <= SRIJAN_MAX_PAYLOAD &&
                  sizeof(NodeCFeedback) <= SRIJAN_MAX_PAYLOAD,
              "payload too big for a SRIJAN frame");
static_assert(PACKET_IRRIGATION_COMMAND == SRIJAN_TYPE_COMMAND && PACKET_IRRIGATION_COMPLETE == SRIJAN_TYPE_COMPLETE &&
                  FLAG_EMERGENCY == SRIJAN_FLAG_EMERGENCY,
              "SRIJAN's replay-persistence rules assume these values equal the protocol's: keep them in sync");
static SrijanContext g_srijan;
static bool g_securityReady = false;
// The sealed bytes of the command being delivered. A retry re-sends THESE bytes, so Node C
// sees the same (boot_id, seq) and can recognise a retransmission instead of a new command.
static uint8_t g_cmdFrame[SRIJAN_MAX_FRAME];
static size_t g_cmdFrameLen = 0;
#else
static uint16_t s_outboundSeq = 0;  // legacy (CRC16) frame sequence
#endif

// Freshness token of Node C's latest heartbeat (srijan_challenge.h). Every irrigation command is
// stamped with it, so a recorded command stops working after about two heartbeat periods.
static ChallengeHolder g_challenge;
static volatile bool g_commandPathReady = false;  // mirrored for decision_task (single-byte, race-free)
static volatile bool g_radioOnline      = false;  // set once LoRa.begin() has succeeded

bool loraCommandPathReady()
{
#ifdef DEVELOPMENT_MODE
    return true;  // bench mode has no radio: the simulated Node C needs no freshness token
#else
    return g_commandPathReady;
#endif
}

bool loraRadioOnline()
{
    return g_radioOnline;
}

// ─────────────────────────────────────────────────────────────────────────────
// Forward declarations
// ─────────────────────────────────────────────────────────────────────────────
static uint16_t crc16Modbus(const uint8_t *data, size_t length);
static void handleSensorPacket(const uint8_t *buf, int size);
static void handleFeedbackPacket(const uint8_t *buf, int size);
static void handleHeartbeatPacket(const uint8_t *buf, int size);
static bool transmitCommand(const NodeCCommand &cmd, uint16_t seq, bool isRetry);
static void handleAckPacket(const uint8_t *buf, int size);
static void processSensorRecord(const MasterSensorRecord &payload);
static void processFeedback(const NodeCFeedback &payload);
static void processHeartbeat(const NodeCHeartbeat &payload);
static void processAck(uint16_t ackSeq, uint8_t ackStatus);

// ─────────────────────────────────────────────────────────────────────────────
// CRC-16/Modbus
// ─────────────────────────────────────────────────────────────────────────────
static uint16_t crc16Modbus(const uint8_t *data, size_t length)
{
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < length; i++) {
        crc ^= (uint16_t)data[i];
        for (int b = 0; b < 8; b++) {
            if (crc & 0x0001) {
                crc >>= 1;
                crc ^= 0xA001;
            } else {
                crc >>= 1;
            }
        }
    }
    return crc;
}

// ─────────────────────────────────────────────────────────────────────────────
// handleSensorPacket — Node A → Node B
// Validates CRC, injects Node B env data, sets health_flag bits, enqueues.
// ─────────────────────────────────────────────────────────────────────────────
static void handleSensorPacket(const uint8_t *buf, int size)
{
    if (size != (int)sizeof(LoRaSensorPacket)) {
        LOG_WARN("LORA", "REJECTED sensor pkt: size %d != %d", size, (int)sizeof(LoRaSensorPacket));
        return;
    }

    LoRaSensorPacket pkt;
    memcpy(&pkt, buf, sizeof(pkt));

    // Magic byte check
    if (pkt.header.magic_byte != LORA_MAGIC_BYTE) {
        LOG_WARN("LORA", "REJECTED: bad magic 0x%02X", pkt.header.magic_byte);
        return;
    }

    // CRC check (over all bytes except the last 2)
    uint16_t computed = crc16Modbus(buf, sizeof(LoRaSensorPacket) - 2);
    uint16_t received;
    memcpy(&received, &pkt.crc16, sizeof(uint16_t));
    if (computed != received) {
        LOG_WARN("LORA", "REJECTED: CRC fail computed=0x%04X received=0x%04X", computed, received);
        return;
    }

    processSensorRecord(pkt.payload);
}

static void processSensorRecord(const MasterSensorRecord &payloadIn)
{
    MasterSensorRecord rec;
    memcpy(&rec, &payloadIn, sizeof(rec));

    // ── Node B local environment injection ───────────────────────────────────
    // injectEnvironmentData() reads the mutex-protected cache filled by
    // vEnvironmentTask. NAN is returned if a sensor is offline.
    float envTemp, envPressure, envRainfall;
    injectEnvironmentData(envTemp, envPressure, envRainfall);

    rec.air_temp = envTemp;
    rec.pressure = envPressure;
    rec.rainfall = envRainfall;

    // ── Augment health_flag with Node B peripheral status ────────────────────
    // Node A's own fault bits are already set in rec.health_flag.
    // We OR in Node B bits — never overwrite Node A's bits.
    if (isnan(envTemp) || isnan(envPressure)) {
        rec.health_flag |= HEALTH_NODEB_BMP280_FAULT;
    }
    if (isnan(envRainfall)) {
        rec.health_flag |= HEALTH_NODEB_RAIN_FAULT;
    }
    if (!rec.gps_valid) {
        // Informational only — decision_task masks this bit out of its safety gate.
        rec.health_flag |= HEALTH_NODEA_GPS_FAULT;
    }

    LOG_INFO("LORA", "Node A pkt valid | id=%s | VWC=%.1f%% | AirT=%s | Rain=%s | flags=0x%02X", rec.record_id,
             rec.vwc_percent, isnan(envTemp) ? "OFFLINE" : String(envTemp, 1).c_str(),
             isnan(envRainfall) ? "OFFLINE" : String(envRainfall, 2).c_str(), rec.health_flag);

    // ── FMEA P1: drop newest if sensorQueue is full ──────────────────────────
    if (sensorQueue != nullptr) {
        if (xQueueSend(sensorQueue, &rec, pdMS_TO_TICKS(10)) != pdPASS) {
            LOG_WARN("LORA", "sensorQueue full — record dropped (P1 policy)");
        } else {
            reportNodeASeen((int8_t)LoRa.packetRssi());
        }
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// handleFeedbackPacket — Node C → Node B (pump completion report)
// FMEA P0: feedbackQueue must NEVER drop — portMAX_DELAY on send.
// ─────────────────────────────────────────────────────────────────────────────
static void handleFeedbackPacket(const uint8_t *buf, int size)
{
    if (size != (int)sizeof(LoRaFeedbackPacket)) {
        LOG_WARN("LORA", "REJECTED feedback pkt: size %d != %d", size, (int)sizeof(LoRaFeedbackPacket));
        return;
    }

    LoRaFeedbackPacket pkt;
    memcpy(&pkt, buf, sizeof(pkt));

    uint16_t computed = crc16Modbus(buf, sizeof(LoRaFeedbackPacket) - 2);
    uint16_t received;
    memcpy(&received, &pkt.crc16, sizeof(uint16_t));
    if (computed != received) {
        LOG_WARN("LORA", "REJECTED feedback CRC fail");
        return;
    }

    processFeedback(pkt.payload);
}

static void processFeedback(const NodeCFeedback &payloadIn)
{
    NodeCFeedback fb;
    memcpy(&fb, &payloadIn, sizeof(fb));

    LOG_INFO("LORA", "Node C feedback | cmd=%s | delivered=%.1f L | runtime=%u s | status=0x%02X", fb.command_id,
             fb.delivered_volume_l, fb.runtime_sec, fb.status_flag);

    // P0 policy: block until feedbackQueue has space — irrigation audit MUST land
    if (feedbackQueue != nullptr) {
        xQueueSend(feedbackQueue, &fb, portMAX_DELAY);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Node C reboot tracking — the heartbeat carries Node C's persistent boot counter
// and reset reason, so a brownout / watchdog reset at the pump becomes a visible
// system log entry (SD + cloud) instead of an invisible glitch.
// ─────────────────────────────────────────────────────────────────────────────
static const char *resetReasonName(uint8_t r)
{
    switch ((esp_reset_reason_t)r) {
        case ESP_RST_POWERON: return "POWERON";
        case ESP_RST_EXT: return "EXTERNAL";
        case ESP_RST_SW: return "SOFTWARE";
        case ESP_RST_PANIC: return "PANIC";
        case ESP_RST_INT_WDT: return "INT_WDT";
        case ESP_RST_TASK_WDT: return "TASK_WDT";
        case ESP_RST_WDT: return "WDT";
        case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
        case ESP_RST_BROWNOUT: return "BROWNOUT";
        default: return "UNKNOWN";
    }
}

static void trackNodeCReboot(const NodeCHeartbeat &hb)
{
    static bool haveBaseline  = false;
    static uint32_t lastCount = 0;

    if (!haveBaseline) {
        haveBaseline = true;
        lastCount    = hb.reboot_count;
        LOG_INFO("LORA", "Node C boot #%lu, last reset reason: %s", (unsigned long)hb.reboot_count,
                 resetReasonName(hb.reset_reason));
        return;
    }
    if (hb.reboot_count == lastCount) return;

    bool abnormal =
        (hb.reset_reason != ESP_RST_POWERON && hb.reset_reason != ESP_RST_SW && hb.reset_reason != ESP_RST_EXT);
    LOG_WARN("LORA", "Node C REBOOTED: boot #%lu -> #%lu, reason %s", (unsigned long)lastCount,
             (unsigned long)hb.reboot_count, resetReasonName(hb.reset_reason));

    SystemEventLog entry;
    memset(&entry, 0, sizeof(entry));
    entry.severity     = abnormal ? ERR_LEVEL_3_CRITICAL : ERR_LEVEL_2_OPERATIONAL;
    entry.boot_time_ms = (uint32_t)millis();
    strncpy(entry.source, "LORA_TASK", sizeof(entry.source) - 1);
    snprintf(entry.message, sizeof(entry.message), "Node C reboot #%lu reason=%s", (unsigned long)hb.reboot_count,
             resetReasonName(hb.reset_reason));
    pushLog(entry);

    lastCount = hb.reboot_count;
}

// ─────────────────────────────────────────────────────────────────────────────
// handleHeartbeatPacket — Node C → Node B (alive ping)
// FMEA P2: fire-and-forget, drop if full — not mission-critical
// ─────────────────────────────────────────────────────────────────────────────
static void handleHeartbeatPacket(const uint8_t *buf, int size)
{
    if (size != (int)sizeof(LoRaHeartbeatPacket)) {
        return;
    }

    LoRaHeartbeatPacket pkt;
    memcpy(&pkt, buf, sizeof(pkt));

    uint16_t computed = crc16Modbus(buf, sizeof(LoRaHeartbeatPacket) - 2);
    uint16_t received;
    memcpy(&received, &pkt.crc16, sizeof(uint16_t));
    if (computed != received) return;

    processHeartbeat(pkt.payload);
}

static void processHeartbeat(const NodeCHeartbeat &payloadIn)
{
    NodeCHeartbeat hb;
    memcpy(&hb, &payloadIn, sizeof(hb));

    LOG_INFO("LORA", "Node C heartbeat | bat=%.2f V | status=0x%02X", hb.battery_voltage, hb.status_flag);
    trackNodeCReboot(hb);
    challenge_holder_update(&g_challenge, hb.challenge, (uint32_t)millis());

    if (heartbeatQueue != nullptr) {
        xQueueSend(heartbeatQueue, &hb, 0);  // P2: drop if full
    }

    reportNodeCSeen(hb.battery_voltage, hb.status_flag, (int8_t)LoRa.packetRssi());
}

// ─────────────────────────────────────────────────────────────────────────────
// Command delivery tracking (ACK + retry). The tracker only decides WHEN to retry;
// everything here is non-blocking, so sensor/feedback reception continues while a
// command is waiting for its ACK.
// ─────────────────────────────────────────────────────────────────────────────
static AckTracker g_ackTracker;

// No ACK after every retry: we do not know whether Node C ever received the command.
// Close the loop for decision_task with a synthetic FAILED feedback (marked by
// FEEDBACK_SYNTH_NOACK_RUNTIME) so it frees its in-flight slot and starts the fault
// cool-down. If Node C DID run the cycle, its real feedback is still accounted.
// `neverSent` distinguishes "we could not even transmit it" (no fresh token, security not ready) from
// "we transmitted it and nobody answered", because the cause and the log message differ.
static void reportCommandUndelivered(const NodeCCommand &cmd, bool neverSent)
{
    if (cmd.target_volume_l < 0.0f) {
        if (neverSent) {
            LOG_ERROR("LORA", "EMERGENCY STOP could NOT be sent (security layer not ready)!");
        } else {
            LOG_ERROR("LORA", "EMERGENCY STOP not acknowledged after %d attempts - Node C unreachable!",
                      MAX_LORA_RETRIES + 1);
        }
        SystemEventLog entry;
        memset(&entry, 0, sizeof(entry));
        entry.severity     = ERR_LEVEL_3_CRITICAL;
        entry.boot_time_ms = (uint32_t)millis();
        strncpy(entry.source, "LORA_TASK", sizeof(entry.source) - 1);
        strncpy(entry.message,
                neverSent ? "Emergency stop could NOT be sent" : "Emergency stop NOT acknowledged by Node C",
                sizeof(entry.message) - 1);
        pushLog(entry);
        return;
    }

    if (neverSent) {
        LOG_ERROR("LORA", "Command %s was never sent - treated as failed", cmd.command_id);
    } else {
        LOG_ERROR("LORA", "No ACK for %s after %d attempts - command presumed undelivered", cmd.command_id,
                  MAX_LORA_RETRIES + 1);
    }

    NodeCFeedback fb;
    memset(&fb, 0, sizeof(fb));
    strncpy(fb.command_id, cmd.command_id, sizeof(fb.command_id) - 1);
    fb.status_flag     = IRRIGATION_FAILED;
    fb.runtime_sec     = FEEDBACK_SYNTH_NOACK_RUNTIME;
    fb.battery_voltage = NAN;
    if (feedbackQueue != nullptr) {
        xQueueSend(feedbackQueue, &fb, portMAX_DELAY);  // P0: never dropped
    }
}

// Node C -> Node B: "got your command, and this is what I did with it".
static void handleAckPacket(const uint8_t *buf, int size)
{
    if (size != (int)sizeof(LoRaAckPacket)) {
        LOG_WARN("LORA", "REJECTED ack pkt: size %d != %d", size, (int)sizeof(LoRaAckPacket));
        return;
    }

    LoRaAckPacket pkt;
    memcpy(&pkt, buf, sizeof(pkt));

    uint16_t computed = crc16Modbus(buf, sizeof(LoRaAckPacket) - 2);
    uint16_t received;
    memcpy(&received, &pkt.crc16, sizeof(uint16_t));
    if (computed != received) {
        LOG_WARN("LORA", "REJECTED ack CRC fail");
        return;
    }

    processAck(pkt.payload.acknowledged_sequence, pkt.payload.status);
}

static void processAck(uint16_t ackSeq, uint8_t ackStatus)
{
    switch (tracker_on_ack(&g_ackTracker, ackSeq, ackStatus)) {
        case TRACKER_ACK_ACCEPTED:
            LOG_INFO("LORA", "Command ACKed by Node C | seq=%u status=0x%02X", ackSeq, ackStatus);
            break;
        case TRACKER_ACK_REJECTED_BUSY: LOG_WARN("LORA", "Node C REJECTED command: BUSY (seq=%u)", ackSeq); break;
        case TRACKER_ACK_REJECTED_STALE:
            LOG_WARN("LORA", "Node C REJECTED command: STALE freshness token (seq=%u)", ackSeq);
            break;
        case TRACKER_ACK_REJECTED_INVALID: LOG_WARN("LORA", "Node C REJECTED command: INVALID (seq=%u)", ackSeq); break;
        default: LOG_DEBUG("LORA", "Stray ACK ignored (seq=%u)", ackSeq); break;
    }
}

#if SRIJAN_ENABLED
// Put an already-sealed frame on the air.
static bool transmitSecureFrame(const uint8_t *frame, size_t len)
{
    if (!lockSPI(500)) {
        LOG_ERROR("LORA", "SPI mutex timeout - frame not sent");
        return false;
    }
    LoRa.beginPacket();
    LoRa.write(frame, len);
    bool ok = (bool)LoRa.endPacket();
    unlockSPI();
    if (!ok) LOG_ERROR("LORA", "LoRa.endPacket() failed");
    return ok;
}

// Authenticate, decrypt and route one received frame.
static void handleSecureFrame(const uint8_t *buf, int size)
{
    if (!g_securityReady) {
        LOG_WARN("LORA", "Frame dropped: SRIJAN not ready");
        return;
    }
    SrijanMessage m;
    SrijanResult r = srijan_open(&g_srijan, buf, (size_t)size, &m);
    if (r == SRIJAN_ERR_NOT_FOR_ME) return;

    if (r != SRIJAN_OK) {
        LOG_WARN("LORA", "SRIJAN rejected frame (%s) len=%d", srijan_result_name(r), size);
        // A forged or corrupted frame is worth an event in the logs, but never one per frame:
        // an attacker could otherwise flood the SD card and the cloud queue.
        static uint32_t lastSecEventMs = 0;
        if ((r == SRIJAN_ERR_AUTH || r == SRIJAN_ERR_REPLAY) && (millis() - lastSecEventMs) > 60000UL) {
            lastSecEventMs = millis();
            SystemEventLog entry;
            memset(&entry, 0, sizeof(entry));
            entry.severity     = ERR_LEVEL_2_OPERATIONAL;
            entry.boot_time_ms = (uint32_t)millis();
            strncpy(entry.source, "LORA_TASK", sizeof(entry.source) - 1);
            snprintf(entry.message, sizeof(entry.message), "SRIJAN rejected %s (auth=%lu replay=%lu)",
                     srijan_result_name(r), (unsigned long)g_srijan.stats.rejected_auth,
                     (unsigned long)g_srijan.stats.rejected_replay);
            pushLog(entry);
        }
        return;
    }

    switch (m.type) {
        case PACKET_SENSOR_DATA:
            if (m.sender == NODE_A_ADDRESS && m.length == sizeof(MasterSensorRecord)) {
                MasterSensorRecord rec;
                memcpy(&rec, m.payload, sizeof(rec));
                processSensorRecord(rec);
                return;
            }
            break;
        case PACKET_IRRIGATION_COMPLETE:
            if (m.sender == NODE_C_ADDRESS && m.length == sizeof(NodeCFeedback)) {
                NodeCFeedback fb;
                memcpy(&fb, m.payload, sizeof(fb));
                processFeedback(fb);
                return;
            }
            break;
        case PACKET_HEARTBEAT:
            if (m.sender == NODE_C_ADDRESS && m.length == sizeof(NodeCHeartbeat)) {
                NodeCHeartbeat hb;
                memcpy(&hb, m.payload, sizeof(hb));
                processHeartbeat(hb);
                return;
            }
            break;
        case PACKET_COMMAND_ACK:
            if (m.sender == NODE_C_ADDRESS && m.length == sizeof(AckPayload)) {
                AckPayload ap;
                memcpy(&ap, m.payload, sizeof(ap));
                processAck(ap.acknowledged_sequence, ap.status);
                return;
            }
            break;
        default: break;
    }
    LOG_WARN("LORA", "Authenticated frame with unexpected type=0x%02X len=%u from 0x%02X dropped", m.type, m.length,
             m.sender);
}
#endif

// ─────────────────────────────────────────────────────────────────────────────
// transmitCommand — Node B → Node C
// Wraps NodeCCommand in a LoRaCommandPacket, signs with CRC, transmits.
// Returns true if LoRa.endPacket() reported success.
// ─────────────────────────────────────────────────────────────────────────────
static bool transmitCommand(const NodeCCommand &cmd, uint16_t seq, bool isRetry)
{
    LoRaCommandPacket txPkt;
    memset(&txPkt, 0, sizeof(txPkt));

    txPkt.header.magic_byte       = LORA_MAGIC_BYTE;
    txPkt.header.protocol_version = LORA_PROTOCOL_VERSION;
    txPkt.header.sender_id        = NODE_B_ADDRESS;
    txPkt.header.receiver_id      = NODE_C_ADDRESS;
    txPkt.header.packet_type      = PACKET_IRRIGATION_COMMAND;
    txPkt.header.payload_length   = sizeof(NodeCCommand);
    // Emergency stop sentinel: target_volume_l < 0 → FLAG_EMERGENCY. Every command,
    // emergency included, asks for an ACK and is retried until one arrives.
    // A retry keeps the original sequence id so Node C can tell it is a repeat.
    bool isEmergencyStop = (cmd.target_volume_l < 0.0f);
    txPkt.header.flags =
        (uint8_t)(FLAG_ACK_REQUIRED | (isEmergencyStop ? FLAG_EMERGENCY : 0) | (isRetry ? FLAG_IS_RETRY : 0));
    txPkt.header.sequence_id = seq;

    memcpy(&txPkt.payload, &cmd, sizeof(NodeCCommand));

    txPkt.crc16 = crc16Modbus((uint8_t *)&txPkt, sizeof(LoRaCommandPacket) - 2);

    if (!lockSPI(500)) {
        LOG_ERROR("LORA", "SPI mutex timeout — command not sent");
        return false;
    }

    LoRa.beginPacket();
    LoRa.write((uint8_t *)&txPkt, sizeof(LoRaCommandPacket));
    bool ok = (bool)LoRa.endPacket();

    unlockSPI();

    if (ok) {
        LOG_INFO("LORA", "Command %s | id=%s | vol=%.1f L | seq=%u", isRetry ? "RE-SENT" : "sent", cmd.command_id,
                 cmd.target_volume_l, seq);
    } else {
        LOG_ERROR("LORA", "LoRa.endPacket() failed");
    }

    return ok;
}

// First transmission of a command. `ackSeq` receives the number Node C will echo in its ACK
// (legacy: the frame sequence id; SRIJAN: the low 16 bits of the SRIJAN seq). Returns false
// if the command could not even be sent (SRIJAN not ready or seal failed): the caller then
// reports it undelivered instead of waiting for an ACK that cannot come.
static bool sendNewCommand(NodeCCommand &cmd, uint16_t *ackSeq)
{
    // Freshness token. An emergency stop carries none and is NEVER withheld; any other command
    // is withheld when we have not heard Node C recently enough for its token to still be valid.
    const bool isStopFrame = (cmd.target_volume_l < 0.0f);
    if (isStopFrame) {
        cmd.challenge = 0;
    } else {
        uint32_t token = 0;
        if (!challenge_holder_get(&g_challenge, (uint32_t)millis(), CHALLENGE_MAX_AGE_MS, &token)) {
            LOG_WARN("LORA", "Command %s WITHHELD: no recent Node C heartbeat, so no valid freshness token",
                     cmd.command_id);
            return false;
        }
        cmd.challenge = token;
    }

#if SRIJAN_ENABLED
    if (!g_securityReady) {
        LOG_ERROR("LORA", "SRIJAN not ready - command %s NOT sent", cmd.command_id);
        return false;
    }
    bool isEmergencyStop = (cmd.target_volume_l < 0.0f);
    uint8_t flags        = (uint8_t)(FLAG_ACK_REQUIRED | (isEmergencyStop ? FLAG_EMERGENCY : 0));
    SrijanResult r = srijan_seal(&g_srijan, PACKET_IRRIGATION_COMMAND, flags, NODE_C_ADDRESS, (const uint8_t *)&cmd,
                                 sizeof(cmd), g_cmdFrame, sizeof(g_cmdFrame), &g_cmdFrameLen);
    if (r != SRIJAN_OK) {
        LOG_ERROR("LORA", "SRIJAN seal failed: %s - command %s NOT sent", srijan_result_name(r), cmd.command_id);
        return false;
    }
    *ackSeq = (uint16_t)(g_srijan.next_seq - 1);
    bool ok = transmitSecureFrame(g_cmdFrame, g_cmdFrameLen);
    LOG_INFO("LORA", "Secure command sent | id=%s | vol=%.1f L | boot=%lu seq=%lu | %s", cmd.command_id,
             cmd.target_volume_l, (unsigned long)g_srijan.boot_id, (unsigned long)(g_srijan.next_seq - 1),
             ok ? "OK" : "TX FAILED (will retry)");
    return true;  // sealed; a failed transmit is retried like a lost ACK
#else
    *ackSeq = ++s_outboundSeq;
    transmitCommand(cmd, *ackSeq, false);
    return true;
#endif
}

// Re-send the command currently waiting for its ACK (identical bytes, same sequence).
static void resendCommand(void)
{
#if SRIJAN_ENABLED
    transmitSecureFrame(g_cmdFrame, g_cmdFrameLen);
#else
    transmitCommand(g_ackTracker.cmd, g_ackTracker.seq, true);
#endif
}

#ifdef SIMULATED_NODE_A
// ─────────────────────────────────────────────────────────────────────────────
// Simulated Node A (config.h SIMULATED_NODE_A) — Node B <-> Node C testing without Node A.
// Builds the record the real Node A would send and hands it to processSensorRecord(), the same
// path a received radio packet takes: Node B's own weather readings and health bits are added,
// Node A is marked as seen, and the decision engine handles it exactly like a real reading.
// ─────────────────────────────────────────────────────────────────────────────
static void simulatedNodeASend(float vwc)
{
    static uint32_t seq       = 0;
    static uint32_t bootToken = esp_random();
    MasterSensorRecord r;
    memset(&r, 0, sizeof(r));
    seq++;
    snprintf(r.record_id, sizeof(r.record_id), "SIMA_%08lX_%04lX", (unsigned long)bootToken, (unsigned long)seq);
    r.boot_time_ms    = millis();
    r.record_sequence = seq;
    r.timestamp_valid = 0;  // no GPS time: Node B stamps it from its RTC, as for a real Node A without a fix
    r.vwc_percent     = vwc;
    r.soil_temp       = 24.0f;
    r.ec              = 1.2f;
    r.ph              = 6.8f;
    r.nitrogen        = 45.0f;
    r.phosphorus      = 30.0f;
    r.potassium       = 180.0f;
    r.gps_valid       = 0;
    r.humidity        = NAN;  // Node A has no humidity sensor
    r.health_flag     = HEALTH_OK;
    LOG_INFO("SIMA", "Simulated Node A reading #%lu: VWC=%.1f%%", (unsigned long)seq, vwc);
    processSensorRecord(r);
}

// Called from the LoRa task loop: sends a reading every SIM_NODE_A_INTERVAL_MS and reads
// "vwc <percent>" / "send" lines typed into the Serial Monitor.
static void simulatedNodeATick(void)
{
    static bool started     = false;
    static uint32_t lastMs  = 0;
    static float vwc        = SIM_NODE_A_VWC;
    static char line[24];
    static uint8_t len      = 0;
    const uint32_t now      = millis();
    bool sendNow            = false;

    if (!started) {
        started = true;
        lastMs  = now - SIM_NODE_A_INTERVAL_MS + SIM_NODE_A_FIRST_MS;
        LOG_WARN("SIMA", "SIMULATED NODE A active: soil VWC=%.1f%%, a reading every %lu s, first in %lu s.", vwc,
                 (unsigned long)(SIM_NODE_A_INTERVAL_MS / 1000), (unsigned long)(SIM_NODE_A_FIRST_MS / 1000));
        LOG_WARN("SIMA", "Type + Enter: 'vwc 30' soil moisture | 'send' reading now | 'stop' emergency stop | "
                         "'irrigate' irrigate now");
    }

    while (Serial.available()) {
        const char c = (char)Serial.read();
        if (c == '\r') continue;
        if (c != '\n' && len < sizeof(line) - 1) {
            line[len++] = c;
            continue;
        }
        line[len] = '\0';
        len       = 0;
        float v   = 0.0f;
        if (sscanf(line, "vwc %f", &v) == 1 && v >= 0.0f && v <= 100.0f) {
            vwc = v;
            LOG_INFO("SIMA", "Simulated soil moisture set to %.1f%% (used from the next reading)", vwc);
        } else if (strcmp(line, "send") == 0) {
            sendNow = true;
        } else if (strcmp(line, "stop") == 0) {
            LOG_WARN("SIMA", "Serial 'stop': EMERGENCY STOP, same as the display's STOP button");
            piLinkInjectCommand(PILINK_CMD_EMERGENCY_STOP);
        } else if (strcmp(line, "irrigate") == 0) {
            LOG_WARN("SIMA", "Serial 'irrigate': IRRIGATE NOW, same as the display's button");
            piLinkInjectCommand(PILINK_CMD_IRRIGATE_NOW);
        } else if (line[0] != '\0') {
            LOG_WARN("SIMA", "Unknown input '%s': use 'vwc <0-100>', 'send', 'stop' or 'irrigate'", line);
        }
    }

    if (sendNow || now - lastMs >= SIM_NODE_A_INTERVAL_MS) {
        lastMs = now;
        simulatedNodeASend(vwc);
    }
}
#endif  // SIMULATED_NODE_A

// ─────────────────────────────────────────────────────────────────────────────
// vLoraTask
// ─────────────────────────────────────────────────────────────────────────────
void vLoraTask(void *pvParameters)
{
    (void)pvParameters;

    LOG_INFO("LORA", "Booting LoRa transceiver...");
    LOG_DEBUG("LORA", "Expected LoRaSensorPacket size  : %d bytes", (int)sizeof(LoRaSensorPacket));
    LOG_DEBUG("LORA", "Expected LoRaCommandPacket size : %d bytes", (int)sizeof(LoRaCommandPacket));
    LOG_DEBUG("LORA", "Expected LoRaFeedbackPacket size: %d bytes", (int)sizeof(LoRaFeedbackPacket));

    LoRa.setPins(LORA_CS_PIN, LORA_RST_PIN, LORA_IRQ_PIN);

    // A radio that does not answer (loose wire, no power, not fitted) is retried for as long as it takes.
    // Ending the task instead would leave a dead entry in the health table: the watchdog would read it as
    // "stale" and reboot the whole gateway every two minutes, which can not fix a missing module.
    // The ping keeps the watchdog informed that the task is alive and simply waiting for its hardware.
    bool radioReady = false;
    for (uint32_t attempt = 1; !radioReady; attempt++) {
        healthPing(HTASK_LORA);
        if (!lockSPI(2000)) {
            LOG_ERROR("LORA", "SPI bus busy at radio start-up (attempt %lu), retrying", (unsigned long)attempt);
        } else if (!LoRa.begin((long)LORA_FREQUENCY_HZ)) {
            unlockSPI();
            if (attempt == 1 || attempt % LORA_INIT_LOG_EVERY == 0) {
                LOG_ERROR("LORA",
                          "LoRa.begin() failed (attempt %lu). Check the SPI wiring and the module's 3.3 V supply. "
                          "Retrying every %d s.",
                          (unsigned long)attempt, LORA_INIT_RETRY_MS / 1000);
            }
        } else {
            LoRa.setSpreadingFactor(LORA_SPREADING_FACTOR);
            LoRa.setSignalBandwidth((long)LORA_SIGNAL_BANDWIDTH);
            LoRa.setCodingRate4(LORA_CODING_RATE);
            LoRa.setSyncWord(LORA_SYNC_WORD);
            LoRa.setPreambleLength(LORA_PREAMBLE_LENGTH);
            LoRa.setTxPower(LORA_TX_POWER_DBM);
            unlockSPI();
            radioReady = true;
        }
        if (!radioReady) {
            vTaskDelay(pdMS_TO_TICKS(LORA_INIT_RETRY_MS));
        }
    }

    g_radioOnline = true;
    LOG_INFO("LORA", "Hardware online. Transceiver active.");

#if SRIJAN_ENABLED
    {
        static const uint8_t keyAB[16] = SRIJAN_KEY_A_B_BYTES;
        static const uint8_t keyBC[16] = SRIJAN_KEY_B_C_BYTES;
        g_securityReady                = srijan_esp32_begin(&g_srijan, SRIJAN_NODE_B, keyAB, keyBC);
        if (g_securityReady) {
            LOG_INFO("LORA", "SRIJAN secure link ready (boot #%lu)", (unsigned long)g_srijan.boot_id);
        } else {
            LOG_ERROR("LORA", "SRIJAN NOT ready: all radio traffic is rejected and nothing is transmitted");
        }
    }
#endif

    tracker_init(&g_ackTracker);
    challenge_holder_init(&g_challenge);

    for (;;) {
        healthPing(HTASK_LORA);
        {
            uint32_t unused    = 0;
            g_commandPathReady = challenge_holder_get(&g_challenge, (uint32_t)millis(), CHALLENGE_MAX_AGE_MS, &unused);
        }

        // ── 1. TRANSMIT PHASE: Check commandQueue for outbound irrigation command ──
        // commandQueue P0: non-blocking receive on our side — we consume and send.
        NodeCCommand cmd;
        if (commandQueue != nullptr) {
            if (!tracker_active(&g_ackTracker)) {
                if (xQueueReceive(commandQueue, &cmd, 0) == pdPASS) {
                    uint16_t seq = 0;
                    if (sendNewCommand(cmd, &seq)) {
                        tracker_start(&g_ackTracker, cmd, seq, millis(), LORA_ACK_TIMEOUT_MS);
                    } else {
                        reportCommandUndelivered(cmd, true);
                    }
                }
            } else if (xQueuePeek(commandQueue, &cmd, 0) == pdPASS && cmd.target_volume_l < 0.0f) {
                // An emergency stop never waits behind a command that is still unacknowledged.
                xQueueReceive(commandQueue, &cmd, 0);
                NodeCCommand superseded = g_ackTracker.cmd;
                LOG_WARN("LORA", "Emergency stop supersedes unacknowledged command %s", superseded.command_id);
                reportCommandUndelivered(superseded, false);
                uint16_t seq = 0;
                if (sendNewCommand(cmd, &seq)) {
                    tracker_start(&g_ackTracker, cmd, seq, millis(), LORA_ACK_TIMEOUT_MS);
                } else {
                    reportCommandUndelivered(cmd, true);
                }
            }
        }

        // -- 1b. No ACK yet? Re-send (same sequence id), then give up and report --
        switch (tracker_tick(&g_ackTracker, millis(), LORA_ACK_TIMEOUT_MS, MAX_LORA_RETRIES)) {
            case TRACKER_RETRY:
                LOG_WARN("LORA", "No ACK for %s - retry %u/%d", g_ackTracker.cmd.command_id,
                         (unsigned)(g_ackTracker.attempts - 1), MAX_LORA_RETRIES);
                resendCommand();
                break;
            case TRACKER_GIVE_UP: reportCommandUndelivered(g_ackTracker.cmd, false); break;
            default: break;
        }

        // ── 2. RECEIVE PHASE: Parse any incoming packet ───────────────────────────
        if (!lockSPI(50)) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        int packetSize = LoRa.parsePacket();

        if (packetSize > 0) {
            // Read raw bytes
            uint8_t rxBuf[MAX_LORA_PACKET_SIZE];
            int bytesRead = 0;
            while (LoRa.available() && bytesRead < (int)sizeof(rxBuf)) {
                rxBuf[bytesRead++] = (uint8_t)LoRa.read();
            }

            unlockSPI();

#if SRIJAN_ENABLED
            handleSecureFrame(rxBuf, bytesRead);
#else
            // Peek at packet_type in the header to route correctly
            if (bytesRead >= (int)sizeof(LoRaHeader)) {
                LoRaHeader hdr;
                memcpy(&hdr, rxBuf, sizeof(hdr));

                if (hdr.magic_byte != LORA_MAGIC_BYTE) {
                    LOG_WARN("LORA", "Dropped: bad magic 0x%02X", hdr.magic_byte);
                } else if (hdr.protocol_version != LORA_PROTOCOL_VERSION) {
                    LOG_WARN("LORA", "Dropped: protocol v%u != v%u (firmware mismatch between nodes?)",
                             hdr.protocol_version, LORA_PROTOCOL_VERSION);
                } else {
                    switch (hdr.packet_type) {
                        case PACKET_SENSOR_DATA: handleSensorPacket(rxBuf, bytesRead); break;
                        case PACKET_IRRIGATION_COMPLETE: handleFeedbackPacket(rxBuf, bytesRead); break;
                        case PACKET_HEARTBEAT: handleHeartbeatPacket(rxBuf, bytesRead); break;
                        case PACKET_COMMAND_ACK: handleAckPacket(rxBuf, bytesRead); break;
                        default: LOG_WARN("LORA", "Unknown packet_type=0x%02X, dropped", hdr.packet_type); break;
                    }
                }
            } else {
                LOG_WARN("LORA", "Dropped: too short (%d bytes)", bytesRead);
            }
#endif

        } else {
            unlockSPI();
        }

#ifdef SIMULATED_NODE_A
        simulatedNodeATick();
#endif

        vTaskDelay(pdMS_TO_TICKS(50));
    }
}
