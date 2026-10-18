#include "comms.h"
#include <Arduino.h>
#include <esp_random.h>
#include <LoRa.h>
#include <string.h>

#include "pins.h"
#include "config.h"
#include "enums.h"
#include "structs.h"
#include "lora_protocol.h"
#include "actuators.h"
#include "sensors.h"
#include "diagnostics.h"
#include <srijan_challenge.h>

#if SRIJAN_ENABLED
#include <srijan_esp32.h>
#if __has_include("srijan_keys.h")
#include "srijan_keys.h"
#else
#error "SRIJAN_ENABLED is 1 but srijan_keys.h is missing: run python tools/gen_srijan_keys.py"
#endif
static_assert(NODE_B_ADDRESS == SRIJAN_NODE_B && NODE_C_ADDRESS == SRIJAN_NODE_C,
              "SRIJAN node addresses must equal lora_protocol.h");
static_assert(sizeof(NodeCCommand) <= SRIJAN_MAX_PAYLOAD && sizeof(NodeCFeedback) <= SRIJAN_MAX_PAYLOAD,
              "payload too big for a SRIJAN frame");
static_assert(PACKET_IRRIGATION_COMMAND == SRIJAN_TYPE_COMMAND && PACKET_IRRIGATION_COMPLETE == SRIJAN_TYPE_COMPLETE &&
                  FLAG_EMERGENCY == SRIJAN_FLAG_EMERGENCY,
              "SRIJAN's replay-persistence rules assume these values equal the protocol's: keep them in sync");
static SrijanContext g_srijan;
static bool g_securityReady = false;
// Identity of the last command we acted on, to recognise an exact retransmission.
static bool haveSecureCmd      = false;
static uint32_t lastSecureBoot = 0;
static uint32_t lastSecureSeq  = 0;

// Seal and transmit one payload to Node B.
static bool secureSend(uint8_t type, const void *payload, size_t len)
{
    if (!g_securityReady) {
        Serial.println("[COMMS] SRIJAN not ready - refusing to transmit");
        return false;
    }
    uint8_t frame[SRIJAN_MAX_FRAME];
    size_t frameLen = 0;
    SrijanResult r  = srijan_seal(&g_srijan, type, FLAG_NONE, SRIJAN_NODE_B, (const uint8_t *)payload, len, frame,
                                  sizeof(frame), &frameLen);
    if (r != SRIJAN_OK) {
        Serial.printf("[COMMS] SRIJAN seal failed: %s\n", srijan_result_name(r));
        return false;
    }
    LoRa.beginPacket();
    LoRa.write(frame, frameLen);
    return (bool)LoRa.endPacket();
}
#endif

// ============================================================
// comms.cpp
//
// Note on timing: LoRa.endPacket() is blocking (~150-200ms at SF9) and
// pauses tickActuators() for that duration whenever a feedback or
// heartbeat packet goes out mid-cycle. This is an accepted tradeoff,
// not an oversight — the flow meter's pulse count is captured by ISR
// completely independent of the main loop, so no water-volume data is
// lost during a transmission; the only effect is up to ~200ms of jitter
// on the ACS712 fault-sample cadence and the pump's exact stop instant,
// well within the safety margins the timing constants already carry.
// ============================================================

static uint16_t outboundSeq     = 0;
static uint32_t lastHeartbeatMs = 0;

// Command freshness (srijan_challenge.h): every heartbeat carries a fresh random token and a command
// is accepted only if it echoes the current or the previous one. This stops a recorded command (for
// example one captured while the radio was jammed) from being replayed hours or days later.
static ChallengeIssuer g_challenge;
// Send the first heartbeat soon after boot so Node B can start commanding without a full-period wait.
#define HEARTBEAT_FIRST_DELAY_MS 3000UL
// Heartbeats are spaced HEARTBEAT_INTERVAL_MS +/- HEARTBEAT_JITTER_MS so Node C does not stay in
// lock-step with Node A's periodic transmissions after a simultaneous power-up (collisions).
#define HEARTBEAT_JITTER_MS 5000UL
static uint32_t heartbeatIntervalMs = HEARTBEAT_INTERVAL_MS;
static uint32_t nextHeartbeatInterval()
{
    return HEARTBEAT_INTERVAL_MS - HEARTBEAT_JITTER_MS + (esp_random() % (2UL * HEARTBEAT_JITTER_MS + 1UL));
}

// ── Duplicate/replay guard — see handleIncomingPacket() ──────────────────
// Deliberately NOT a strict "must be increasing" check: Node B's own
// sequence counter resets to 0 on every Node B reboot, while Node C's
// memory of the last-seen value does not. A monotonic check would start
// rejecting every legitimate command the moment Node B restarts. Instead
// this only catches an EXACT repeat (same sequence_id AND same
// command_id) — the actual shape of a LoRa retransmit, without the
// cross-reboot false-positive risk.
static uint16_t lastAcceptedSeq       = 0;
static char lastAcceptedCommandId[24] = {0};
static uint8_t lastAcceptedAckStatus  = ACK_STATUS_ACCEPTED;  // what we told Node B the first time
static bool haveAcceptedAny           = false;

// ── CRC-16/Modbus — MUST be byte-identical to Node B's implementation ───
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

// ── Transmit a LoRaFeedbackPacket (PACKET_IRRIGATION_COMPLETE) ──────────
static void sendFeedback(const NodeCFeedback &fb)
{
#if SRIJAN_ENABLED
    {
        bool ok = secureSend(PACKET_IRRIGATION_COMPLETE, &fb, sizeof(fb));
        Serial.printf("[COMMS] TX secure feedback | cmd=%s status=0x%02X vol=%.2fL %s\n", fb.command_id, fb.status_flag,
                      fb.delivered_volume_l, ok ? "" : "(TX FAILED)");
        return;
    }
#endif
    LoRaFeedbackPacket pkt;
    memset(&pkt, 0, sizeof(pkt));

    pkt.header.magic_byte       = LORA_MAGIC_BYTE;
    pkt.header.protocol_version = LORA_PROTOCOL_VERSION;
    pkt.header.sender_id        = NODE_C_ADDRESS;
    pkt.header.receiver_id      = NODE_B_ADDRESS;
    pkt.header.packet_type      = PACKET_IRRIGATION_COMPLETE;
    pkt.header.payload_length   = sizeof(NodeCFeedback);
    pkt.header.flags            = FLAG_NONE;
    pkt.header.sequence_id      = ++outboundSeq;
    pkt.payload                 = fb;
    pkt.crc16                   = crc16Modbus((uint8_t *)&pkt, sizeof(LoRaFeedbackPacket) - 2);

    LoRa.beginPacket();
    LoRa.write((uint8_t *)&pkt, sizeof(LoRaFeedbackPacket));
    bool ok = (bool)LoRa.endPacket();

    if (ok) {
        Serial.printf("[COMMS] TX feedback | cmd=%s status=0x%02X vol=%.2fL\n", fb.command_id, fb.status_flag,
                      fb.delivered_volume_l);
    } else {
        Serial.printf("[COMMS] TX FAILED — feedback for cmd=%s did not transmit. "
                      "Node B will not learn this cycle's result.\n",
                      fb.command_id);
    }
}

// ── Transmit a LoRaAckPacket (PACKET_COMMAND_ACK) ───────────────────────
// Tells Node B "your command reached me and this is what I did with it", so it
// can stop retrying long before the pump cycle's final feedback exists.
static void sendAck(uint16_t acknowledgedSeq, uint8_t status)
{
#if SRIJAN_ENABLED
    {
        AckPayload ap;
        ap.acknowledged_sequence = acknowledgedSeq;
        ap.status                = status;
        bool ok                  = secureSend(PACKET_COMMAND_ACK, &ap, sizeof(ap));
        Serial.printf("[COMMS] TX secure ack | seq=%u status=0x%02X %s\n", acknowledgedSeq, status,
                      ok ? "" : "(TX FAILED)");
        return;
    }
#endif
    LoRaAckPacket pkt;
    memset(&pkt, 0, sizeof(pkt));

    pkt.header.magic_byte             = LORA_MAGIC_BYTE;
    pkt.header.protocol_version       = LORA_PROTOCOL_VERSION;
    pkt.header.sender_id              = NODE_C_ADDRESS;
    pkt.header.receiver_id            = NODE_B_ADDRESS;
    pkt.header.packet_type            = PACKET_COMMAND_ACK;
    pkt.header.payload_length         = sizeof(AckPayload);
    pkt.header.flags                  = FLAG_NONE;
    pkt.header.sequence_id            = ++outboundSeq;
    pkt.payload.acknowledged_sequence = acknowledgedSeq;
    pkt.payload.status                = status;
    pkt.crc16                         = crc16Modbus((uint8_t *)&pkt, sizeof(LoRaAckPacket) - 2);

    LoRa.beginPacket();
    LoRa.write((uint8_t *)&pkt, sizeof(LoRaAckPacket));
    bool ok = (bool)LoRa.endPacket();
    Serial.printf("[COMMS] TX ack | seq=%u status=0x%02X %s\n", acknowledgedSeq, status, ok ? "" : "(TX FAILED)");
}

// ── Immediate rejection — command never became a cycle (busy/invalid zone) ─
static void sendRejection(const char *commandId, uint8_t statusFlag)
{
    NodeCFeedback fb;
    memset(&fb, 0, sizeof(fb));
    strncpy(fb.command_id, commandId, sizeof(fb.command_id) - 1);
    fb.status_flag     = statusFlag;
    fb.battery_voltage = readBatteryVoltage();
    sendFeedback(fb);
}

// ── Priority-ordered status for the heartbeat — worst condition wins ─────
// enums.h's NodeCStatus has more values than the old isActuatorIdle() ?
// NODEC_OK : NODEC_PUMP_RUNNING check ever used. Node C already has the
// data for the rest; reporting it costs nothing extra on the wire since
// status_flag is a single byte either way.
static uint8_t determineHeartbeatStatus(float batteryV)
{
    if (idleGuardFaults() != 0) return NODEC_HARDWARE_FAULT;  // welded relay / leaking valve
    if (!isBatteryMonitorOk()) return NODEC_HARDWARE_FAULT;
    if (batteryV < NODEC_BATTERY_LOW_THRESHOLD) return NODEC_LOW_BATTERY;
    if (!isActuatorIdle()) return NODEC_PUMP_RUNNING;
    if (lastCycleFaulted()) return NODEC_FLOW_FAULT;
    return NODEC_OK;
}

// ── Transmit a LoRaHeartbeatPacket (PACKET_HEARTBEAT) ────────────────────
static void sendHeartbeat()
{
    NodeCHeartbeat hb;
    hb.battery_voltage = readBatteryVoltage();
    hb.status_flag     = determineHeartbeatStatus(hb.battery_voltage);
    hb.reboot_count    = getRebootCount();          // lets Node B/cloud see brownouts and
    hb.reset_reason    = getLastResetReasonCode();  // watchdog resets that happen at the pump
    hb.challenge       = challenge_issuer_rotate(&g_challenge, esp_random());  // new freshness token
#if SRIJAN_ENABLED
    {
        bool ok = secureSend(PACKET_HEARTBEAT, &hb, sizeof(hb));
        Serial.printf("[COMMS] TX secure heartbeat | batt=%.2fV status=0x%02X %s\n", hb.battery_voltage, hb.status_flag,
                      ok ? "" : "(TX FAILED)");
        return;
    }
#endif

    LoRaHeartbeatPacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.header.magic_byte       = LORA_MAGIC_BYTE;
    pkt.header.protocol_version = LORA_PROTOCOL_VERSION;
    pkt.header.sender_id        = NODE_C_ADDRESS;
    pkt.header.receiver_id      = NODE_B_ADDRESS;
    pkt.header.packet_type      = PACKET_HEARTBEAT;
    pkt.header.payload_length   = sizeof(NodeCHeartbeat);
    pkt.header.flags            = FLAG_NONE;
    pkt.header.sequence_id      = ++outboundSeq;
    pkt.payload                 = hb;
    pkt.crc16                   = crc16Modbus((uint8_t *)&pkt, sizeof(LoRaHeartbeatPacket) - 2);

    LoRa.beginPacket();
    LoRa.write((uint8_t *)&pkt, sizeof(LoRaHeartbeatPacket));
    bool ok = (bool)LoRa.endPacket();

    if (ok) {
        Serial.printf("[COMMS] TX heartbeat | batt=%.2fV status=0x%02X\n", hb.battery_voltage, hb.status_flag);
    } else {
        Serial.println("[COMMS] TX FAILED — heartbeat did not transmit.");
    }
}

// ── Act on a command that has already been authenticated / validated ──────
// Shared by the legacy (CRC16) and the SRIJAN path. `ackSeq` is what Node B expects
// echoed back in the ACK: the legacy sequence id, or the low 16 bits of the SRIJAN seq.
static void executeCommand(const NodeCCommand &cmd, uint8_t flags, uint16_t ackSeq)
{
    // ── Emergency stop takes priority over everything, from any state ───
    if (flags & FLAG_EMERGENCY) {
        // Stop FIRST. sendAck() blocks in LoRa.endPacket() for ~150-200 ms and the pump must
        // not keep running for that long after an emergency stop.
        emergencyStop();
        lastAcceptedAckStatus = ACK_STATUS_ACCEPTED;
        sendAck(ackSeq, ACK_STATUS_ACCEPTED);
        return;  // feedback (IRRIGATION_ABORTED) is sent by tickComms()
                 // once actuators.cpp finishes its bleed-and-close sequence
    }

    // ── Freshness: a command must carry one of our two most recent heartbeat tokens. An emergency
    // stop (handled above) needs none. A rejected command also gets an IRRIGATION_FAILED feedback so
    // Node B closes the cycle on its side.
    if (!challenge_issuer_accepts(&g_challenge, cmd.challenge)) {
        Serial.printf("[COMMS] REJECT - stale or missing freshness token 0x%08lX (cmd=%s)\n",
                      (unsigned long)cmd.challenge, cmd.command_id);
        lastAcceptedAckStatus = ACK_STATUS_REJECTED_STALE;
        sendAck(ackSeq, ACK_STATUS_REJECTED_STALE);
        sendRejection(cmd.command_id, IRRIGATION_FAILED);
        return;
    }

    // ── Normal command — actuators.cpp owns zone/state/value validation.
    // Node B gets an immediate ACK saying accepted / busy / invalid; a rejected
    // command additionally gets an IRRIGATION_FAILED feedback so the cycle is
    // closed on its side.
    StartResult r         = startPumpCycle(cmd);
    uint8_t ackStatus     = (r == START_OK)     ? ACK_STATUS_ACCEPTED
                            : (r == START_BUSY) ? ACK_STATUS_REJECTED_BUSY
                                                : ACK_STATUS_REJECTED_INVALID;
    lastAcceptedAckStatus = ackStatus;
    sendAck(ackSeq, ackStatus);
    if (r != START_OK) {
        sendRejection(cmd.command_id, IRRIGATION_FAILED);
    }
}

#if SRIJAN_ENABLED
// ── SRIJAN receive path: Node B -> Node C commands ───────────────────────
static void handleIncomingSecure(int packetSize)
{
    uint8_t buf[SRIJAN_MAX_FRAME + 8];
    int n = 0;
    while (LoRa.available()) {
        int b = LoRa.read();
        if (n < (int)sizeof(buf)) buf[n++] = (uint8_t)b;
    }
    if (packetSize <= 0 || packetSize > (int)sizeof(buf)) {
        Serial.printf("[COMMS] REJECT - size %d\n", packetSize);
        return;
    }
    if (!g_securityReady) return;  // cannot authenticate anything: stay inert

    SrijanMessage m;
    SrijanResult r = srijan_open(&g_srijan, buf, (size_t)n, &m);

    if (r == SRIJAN_ERR_REPLAY && m.type == PACKET_IRRIGATION_COMMAND && m.sender == NODE_B_ADDRESS && haveSecureCmd &&
        m.boot_id == lastSecureBoot && m.seq == lastSecureSeq) {
        // Exact retransmission of the command we already handled: Node B probably missed
        // our ACK. Repeat it, never act twice.
        Serial.printf("[COMMS] DUPLICATE secure command seq=%lu - re-sending ACK only\n", (unsigned long)m.seq);
        sendAck((uint16_t)m.seq,
                lastAcceptedAckStatus == ACK_STATUS_ACCEPTED ? ACK_STATUS_DUPLICATE : lastAcceptedAckStatus);
        return;
    }
    if (r != SRIJAN_OK) {
        if (r != SRIJAN_ERR_NOT_FOR_ME) {
            Serial.printf("[COMMS] REJECT (SRIJAN): %s\n", srijan_result_name(r));
        }
        return;
    }
    if (m.type != PACKET_IRRIGATION_COMMAND || m.length != sizeof(NodeCCommand) || m.sender != NODE_B_ADDRESS) {
        Serial.printf("[COMMS] REJECT - unexpected authenticated packet type=0x%02X len=%u\n", m.type, m.length);
        return;
    }

    NodeCCommand cmd;
    memcpy(&cmd, m.payload, sizeof(cmd));
    cmd.command_id[sizeof(cmd.command_id) - 1] = '\0';
    haveSecureCmd                              = true;
    lastSecureBoot                             = m.boot_id;
    lastSecureSeq                              = m.seq;

    digitalWrite(LED_RX_PIN, HIGH);
    Serial.printf("[COMMS] RX secure | boot=%lu seq=%lu cmd=%s vol=%.2fL zone=%u flags=0x%02X\n",
                  (unsigned long)m.boot_id, (unsigned long)m.seq, cmd.command_id, cmd.target_volume_l, cmd.zone_id,
                  m.flags);
    digitalWrite(LED_RX_PIN, LOW);
    executeCommand(cmd, m.flags, (uint16_t)m.seq);
}
#endif

// ── Validate + dispatch an inbound LoRaCommandPacket ─────────────────────
static void handleIncomingPacket(int packetSize)
{
#if SRIJAN_ENABLED
    handleIncomingSecure(packetSize);
    return;
#endif
    if (packetSize != (int)sizeof(LoRaCommandPacket)) {
        Serial.printf("[COMMS] REJECT — size %d != expected %d\n", packetSize, (int)sizeof(LoRaCommandPacket));
        while (LoRa.available()) LoRa.read();  // drain
        return;
    }

    uint8_t rxBuf[sizeof(LoRaCommandPacket)];
    int bytesRead = 0;
    while (LoRa.available() && bytesRead < (int)sizeof(rxBuf)) {
        rxBuf[bytesRead++] = (uint8_t)LoRa.read();
    }

    LoRaCommandPacket pkt;
    memcpy(&pkt, rxBuf, sizeof(pkt));

    if (pkt.header.magic_byte != LORA_MAGIC_BYTE) {
        Serial.printf("[COMMS] REJECT — bad magic 0x%02X\n", pkt.header.magic_byte);
        return;
    }
    if (pkt.header.protocol_version != LORA_PROTOCOL_VERSION) {
        Serial.printf("[COMMS] REJECT — protocol v%u != v%u (firmware mismatch with Node B?)\n",
                      pkt.header.protocol_version, LORA_PROTOCOL_VERSION);
        return;
    }
    if (pkt.header.sender_id != NODE_B_ADDRESS) {
        Serial.printf("[COMMS] REJECT — sender 0x%02X != Node B\n", pkt.header.sender_id);
        return;
    }
    if (pkt.header.receiver_id != NODE_C_ADDRESS) {
        Serial.printf("[COMMS] IGNORE — not addressed to us (0x%02X)\n", pkt.header.receiver_id);
        return;
    }
    if (pkt.header.packet_type != PACKET_IRRIGATION_COMMAND) {
        Serial.printf("[COMMS] REJECT — packet_type 0x%02X != COMMAND\n", pkt.header.packet_type);
        return;
    }

    uint16_t computedCRC = crc16Modbus(rxBuf, sizeof(LoRaCommandPacket) - 2);
    uint16_t receivedCRC;
    memcpy(&receivedCRC, &pkt.crc16, sizeof(uint16_t));
    if (computedCRC != receivedCRC) {
        Serial.printf("[COMMS] REJECT — CRC mismatch computed=0x%04X received=0x%04X\n", computedCRC, receivedCRC);
        return;
    }

    digitalWrite(LED_RX_PIN, HIGH);
    Serial.printf("[COMMS] RX valid | seq=%u cmd=%s vol=%.2fL zone=%u flags=0x%02X\n", pkt.header.sequence_id,
                  pkt.payload.command_id, pkt.payload.target_volume_l, pkt.payload.zone_id, pkt.header.flags);
    digitalWrite(LED_RX_PIN, LOW);

    // ── Duplicate/replay guard — exact repeat of the last accepted packet ─
    if (haveAcceptedAny && pkt.header.sequence_id == lastAcceptedSeq &&
        strncmp(pkt.payload.command_id, lastAcceptedCommandId, sizeof(lastAcceptedCommandId)) == 0) {
        Serial.printf("[COMMS] IGNORE — duplicate of last accepted packet "
                      "(seq=%u cmd=%s), likely a LoRa retransmit.\n",
                      pkt.header.sequence_id, pkt.payload.command_id);
        return;
    }
    lastAcceptedSeq = pkt.header.sequence_id;
    strncpy(lastAcceptedCommandId, pkt.payload.command_id, sizeof(lastAcceptedCommandId) - 1);
    lastAcceptedCommandId[sizeof(lastAcceptedCommandId) - 1] = '\0';
    haveAcceptedAny                                          = true;

    executeCommand(pkt.payload, pkt.header.flags, pkt.header.sequence_id);
}

// ============================================================
// Public API
// ============================================================

void initComms()
{
    pinMode(LED_RX_PIN, OUTPUT);
    digitalWrite(LED_RX_PIN, LOW);

    LoRa.setPins(LORA_SS_PIN, LORA_RST_PIN, LORA_DIO0_PIN);

    if (!LoRa.begin((long)LORA_FREQUENCY_HZ)) {
        Serial.println("[COMMS] CRITICAL: LoRa.begin() failed — check wiring/antenna. Halting.");
        while (true) {
            digitalWrite(LED_RX_PIN, !digitalRead(LED_RX_PIN));
            delay(300);
        }
    }

    LoRa.setSpreadingFactor(LORA_SPREADING_FACTOR);
    LoRa.setSignalBandwidth((long)LORA_SIGNAL_BANDWIDTH);
    LoRa.setCodingRate4(LORA_CODING_RATE);
    LoRa.setSyncWord(LORA_SYNC_WORD);
    LoRa.setPreambleLength(LORA_PREAMBLE_LENGTH);
    LoRa.setTxPower(LORA_TX_POWER_DBM);

#if SRIJAN_ENABLED
    {
        static const uint8_t keyBC[16] = SRIJAN_KEY_B_C_BYTES;
        g_securityReady                = srijan_esp32_begin(&g_srijan, SRIJAN_NODE_C, NULL, keyBC);
        if (!g_securityReady) {
            Serial.println("[COMMS] SRIJAN not ready: commands will be IGNORED and nothing is transmitted");
        }
    }
#endif

    Serial.println("[COMMS] LoRa online — SF9 | BW125 | CR4/5 | SyncWord=0x12");
    Serial.printf("[COMMS] LoRaCommandPacket=%dB  LoRaFeedbackPacket=%dB  LoRaHeartbeatPacket=%dB\n",
                  (int)sizeof(LoRaCommandPacket), (int)sizeof(LoRaFeedbackPacket), (int)sizeof(LoRaHeartbeatPacket));

    challenge_issuer_init(&g_challenge, esp_random());
    lastHeartbeatMs = millis() - HEARTBEAT_INTERVAL_MS + HEARTBEAT_FIRST_DELAY_MS;  // first one in ~3 s
}

void tickComms()
{
    // ── RX phase ──────────────────────────────────────────────────────
    int packetSize = LoRa.parsePacket();
    if (packetSize > 0) {
        handleIncomingPacket(packetSize);
    }

    // ── Drain any completed pump cycle and report it ─────────────────
    NodeCFeedback fb;
    if (popCompletedFeedback(fb)) {
        sendFeedback(fb);
    }

    // ── Periodic heartbeat ────────────────────────────────────────────
    uint32_t now = millis();
    if (now - lastHeartbeatMs >= heartbeatIntervalMs) {
        lastHeartbeatMs     = now;
        heartbeatIntervalMs = nextHeartbeatInterval();
        sendHeartbeat();
    }
}
