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

// ─────────────────────────────────────────────────────────────────────────────
// Forward declarations
// ─────────────────────────────────────────────────────────────────────────────
static uint16_t crc16Modbus(const uint8_t *data, size_t length);
static void     handleSensorPacket(const uint8_t *buf, int size);
static void     handleFeedbackPacket(const uint8_t *buf, int size);
static void     handleHeartbeatPacket(const uint8_t *buf, int size);
static bool     transmitCommand(const NodeCCommand &cmd, uint16_t seq, bool isRetry);
static void     handleAckPacket(const uint8_t *buf, int size);

// ─────────────────────────────────────────────────────────────────────────────
// CRC-16/Modbus
// ─────────────────────────────────────────────────────────────────────────────
static uint16_t crc16Modbus(const uint8_t *data, size_t length)
{
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < length; i++) {
        crc ^= (uint16_t)data[i];
        for (int b = 0; b < 8; b++) {
            if (crc & 0x0001) { crc >>= 1; crc ^= 0xA001; }
            else              { crc >>= 1; }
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
        LOG_WARN("LORA", "REJECTED sensor pkt: size %d != %d",
                 size, (int)sizeof(LoRaSensorPacket));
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
        LOG_WARN("LORA", "REJECTED: CRC fail computed=0x%04X received=0x%04X",
                 computed, received);
        return;
    }

    MasterSensorRecord rec;
    memcpy(&rec, &pkt.payload, sizeof(rec));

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

    LOG_INFO("LORA", "Node A pkt valid | id=%s | VWC=%.1f%% | AirT=%s | Rain=%s | flags=0x%02X",
             rec.record_id, rec.vwc_percent,
             isnan(envTemp)     ? "OFFLINE" : String(envTemp, 1).c_str(),
             isnan(envRainfall) ? "OFFLINE" : String(envRainfall, 2).c_str(),
             rec.health_flag);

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
        LOG_WARN("LORA", "REJECTED feedback pkt: size %d != %d",
                 size, (int)sizeof(LoRaFeedbackPacket));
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

    NodeCFeedback fb;
    memcpy(&fb, &pkt.payload, sizeof(fb));

    LOG_INFO("LORA", "Node C feedback | cmd=%s | delivered=%.1f L | runtime=%u s | status=0x%02X",
             fb.command_id, fb.delivered_volume_l, fb.runtime_sec, fb.status_flag);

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
        case ESP_RST_POWERON:   return "POWERON";
        case ESP_RST_EXT:       return "EXTERNAL";
        case ESP_RST_SW:        return "SOFTWARE";
        case ESP_RST_PANIC:     return "PANIC";
        case ESP_RST_INT_WDT:   return "INT_WDT";
        case ESP_RST_TASK_WDT:  return "TASK_WDT";
        case ESP_RST_WDT:       return "WDT";
        case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
        case ESP_RST_BROWNOUT:  return "BROWNOUT";
        default:                return "UNKNOWN";
    }
}

static void trackNodeCReboot(const NodeCHeartbeat &hb)
{
    static bool     haveBaseline = false;
    static uint32_t lastCount    = 0;

    if (!haveBaseline) {
        haveBaseline = true;
        lastCount = hb.reboot_count;
        LOG_INFO("LORA", "Node C boot #%lu, last reset reason: %s",
                 (unsigned long)hb.reboot_count, resetReasonName(hb.reset_reason));
        return;
    }
    if (hb.reboot_count == lastCount) return;

    bool abnormal = (hb.reset_reason != ESP_RST_POWERON && hb.reset_reason != ESP_RST_SW &&
                     hb.reset_reason != ESP_RST_EXT);
    LOG_WARN("LORA", "Node C REBOOTED: boot #%lu -> #%lu, reason %s",
             (unsigned long)lastCount, (unsigned long)hb.reboot_count, resetReasonName(hb.reset_reason));

    SystemEventLog entry;
    memset(&entry, 0, sizeof(entry));
    entry.severity     = abnormal ? ERR_LEVEL_3_CRITICAL : ERR_LEVEL_2_OPERATIONAL;
    entry.boot_time_ms = (uint32_t)millis();
    strncpy(entry.source, "LORA_TASK", sizeof(entry.source) - 1);
    snprintf(entry.message, sizeof(entry.message), "Node C reboot #%lu reason=%s",
             (unsigned long)hb.reboot_count, resetReasonName(hb.reset_reason));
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

    NodeCHeartbeat hb;
    memcpy(&hb, &pkt.payload, sizeof(hb));

    LOG_INFO("LORA", "Node C heartbeat | bat=%.2f V | status=0x%02X",
             hb.battery_voltage, hb.status_flag);
    trackNodeCReboot(hb);

    if (heartbeatQueue != nullptr) {
        xQueueSend(heartbeatQueue, &hb, 0); // P2: drop if full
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
static void reportCommandUndelivered(const NodeCCommand &cmd)
{
    if (cmd.target_volume_l < 0.0f) {
        LOG_ERROR("LORA", "EMERGENCY STOP not acknowledged after %d attempts - Node C unreachable!",
                  MAX_LORA_RETRIES + 1);
        SystemEventLog entry;
        memset(&entry, 0, sizeof(entry));
        entry.severity     = ERR_LEVEL_3_CRITICAL;
        entry.boot_time_ms = (uint32_t)millis();
        strncpy(entry.source, "LORA_TASK", sizeof(entry.source) - 1);
        strncpy(entry.message, "Emergency stop NOT acknowledged by Node C", sizeof(entry.message) - 1);
        pushLog(entry);
        return;
    }

    LOG_ERROR("LORA", "No ACK for %s after %d attempts - command presumed undelivered",
              cmd.command_id, MAX_LORA_RETRIES + 1);

    NodeCFeedback fb;
    memset(&fb, 0, sizeof(fb));
    strncpy(fb.command_id, cmd.command_id, sizeof(fb.command_id) - 1);
    fb.status_flag     = IRRIGATION_FAILED;
    fb.runtime_sec     = FEEDBACK_SYNTH_NOACK_RUNTIME;
    fb.battery_voltage = NAN;
    if (feedbackQueue != nullptr) {
        xQueueSend(feedbackQueue, &fb, portMAX_DELAY);       // P0: never dropped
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

    switch (tracker_on_ack(&g_ackTracker, pkt.payload.acknowledged_sequence, pkt.payload.status)) {
        case TRACKER_ACK_ACCEPTED:
            LOG_INFO("LORA", "Command ACKed by Node C | seq=%u status=0x%02X",
                     pkt.payload.acknowledged_sequence, pkt.payload.status);
            break;
        case TRACKER_ACK_REJECTED_BUSY:
            LOG_WARN("LORA", "Node C REJECTED command: BUSY (seq=%u)", pkt.payload.acknowledged_sequence);
            break;
        case TRACKER_ACK_REJECTED_INVALID:
            LOG_WARN("LORA", "Node C REJECTED command: INVALID (seq=%u)", pkt.payload.acknowledged_sequence);
            break;
        default:
            LOG_DEBUG("LORA", "Stray ACK ignored (seq=%u)", pkt.payload.acknowledged_sequence);
            break;
    }
}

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
    txPkt.header.flags       = (uint8_t)(FLAG_ACK_REQUIRED |
                                         (isEmergencyStop ? FLAG_EMERGENCY : 0) |
                                         (isRetry ? FLAG_IS_RETRY : 0));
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
        LOG_INFO("LORA", "Command %s | id=%s | vol=%.1f L | seq=%u",
                 isRetry ? "RE-SENT" : "sent", cmd.command_id, cmd.target_volume_l, seq);
    } else {
        LOG_ERROR("LORA", "LoRa.endPacket() failed");
    }

    return ok;
}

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

    if (!lockSPI(2000)) {
        LOG_ERROR("LORA", "CRITICAL: SPI mutex unavailable at init. Task halted.");
        vTaskDelete(NULL);
        return;
    }

    if (!LoRa.begin((long)LORA_FREQUENCY_HZ)) {
        unlockSPI();
        LOG_ERROR("LORA", "CRITICAL: LoRa.begin() failed. Check SPI wiring.");
        vTaskDelete(NULL);
        return;
    }

    LoRa.setSpreadingFactor(LORA_SPREADING_FACTOR);
    LoRa.setSignalBandwidth((long)LORA_SIGNAL_BANDWIDTH);
    LoRa.setCodingRate4(LORA_CODING_RATE);
    LoRa.setSyncWord(LORA_SYNC_WORD);
    LoRa.setPreambleLength(LORA_PREAMBLE_LENGTH);
    LoRa.setTxPower(LORA_TX_POWER_DBM);

    unlockSPI();

    LOG_INFO("LORA", "Hardware online. Transceiver active.");

    uint16_t outboundSeq = 0;
    tracker_init(&g_ackTracker);

    for (;;) {
        healthPing(HTASK_LORA);

        // ── 1. TRANSMIT PHASE: Check commandQueue for outbound irrigation command ──
        // commandQueue P0: non-blocking receive on our side — we consume and send.
        NodeCCommand cmd;
        if (commandQueue != nullptr) {
            if (!tracker_active(&g_ackTracker)) {
                if (xQueueReceive(commandQueue, &cmd, 0) == pdPASS) {
                    uint16_t seq = ++outboundSeq;
                    transmitCommand(cmd, seq, false);
                    tracker_start(&g_ackTracker, cmd, seq, millis(), LORA_ACK_TIMEOUT_MS);
                }
            } else if (xQueuePeek(commandQueue, &cmd, 0) == pdPASS && cmd.target_volume_l < 0.0f) {
                // An emergency stop never waits behind a command that is still unacknowledged.
                xQueueReceive(commandQueue, &cmd, 0);
                NodeCCommand superseded = g_ackTracker.cmd;
                LOG_WARN("LORA", "Emergency stop supersedes unacknowledged command %s",
                         superseded.command_id);
                reportCommandUndelivered(superseded);
                uint16_t seq = ++outboundSeq;
                transmitCommand(cmd, seq, false);
                tracker_start(&g_ackTracker, cmd, seq, millis(), LORA_ACK_TIMEOUT_MS);
            }
        }

        // -- 1b. No ACK yet? Re-send (same sequence id), then give up and report --
        switch (tracker_tick(&g_ackTracker, millis(), LORA_ACK_TIMEOUT_MS, MAX_LORA_RETRIES)) {
            case TRACKER_RETRY:
                LOG_WARN("LORA", "No ACK for %s - retry %u/%d",
                         g_ackTracker.cmd.command_id, (unsigned)(g_ackTracker.attempts - 1),
                         MAX_LORA_RETRIES);
                transmitCommand(g_ackTracker.cmd, g_ackTracker.seq, true);
                break;
            case TRACKER_GIVE_UP:
                reportCommandUndelivered(g_ackTracker.cmd);
                break;
            default:
                break;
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
                        case PACKET_SENSOR_DATA:
                            handleSensorPacket(rxBuf, bytesRead);
                            break;
                        case PACKET_IRRIGATION_COMPLETE:
                            handleFeedbackPacket(rxBuf, bytesRead);
                            break;
                        case PACKET_HEARTBEAT:
                            handleHeartbeatPacket(rxBuf, bytesRead);
                            break;
                        case PACKET_COMMAND_ACK:
                            handleAckPacket(rxBuf, bytesRead);
                            break;
                        default:
                            LOG_WARN("LORA", "Unknown packet_type=0x%02X, dropped",
                                     hdr.packet_type);
                            break;
                    }
                }
            } else {
                LOG_WARN("LORA", "Dropped: too short (%d bytes)", bytesRead);
            }

        } else {
            unlockSPI();
        }

        vTaskDelay(pdMS_TO_TICKS(50));
    }
}
