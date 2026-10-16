#include <Arduino.h>
#include <SPI.h>
#include <LoRa.h>
#include "lora_comms.h"
#include "lora_protocol.h"
#include "pins.h"
#include "config.h"
#include "crc16.h"

#if SRIJAN_ENABLED
#include <srijan_esp32.h>
#if __has_include("srijan_keys.h")
#include "srijan_keys.h"
#else
#error "SRIJAN_ENABLED is 1 but srijan_keys.h is missing: run python tools/gen_srijan_keys.py"
#endif
static_assert(NODE_A_ADDRESS == SRIJAN_NODE_A && NODE_B_ADDRESS == SRIJAN_NODE_B,
              "SRIJAN node addresses must equal lora_protocol.h");
static_assert(sizeof(MasterSensorRecord) <= SRIJAN_MAX_PAYLOAD, "sensor record too big for a SRIJAN frame");
static_assert(PACKET_IRRIGATION_COMMAND == SRIJAN_TYPE_COMMAND && PACKET_IRRIGATION_COMPLETE == SRIJAN_TYPE_COMPLETE &&
              FLAG_EMERGENCY == SRIJAN_FLAG_EMERGENCY,
              "SRIJAN's replay-persistence rules assume these values equal the protocol's: keep them in sync");
static SrijanContext g_srijan;
static bool g_securityReady = false;
#endif

static bool g_loraReady = false;
static uint16_t g_sequenceId = 0;

bool initLora() {
    SPI.begin(LORA_SCK_PIN, LORA_MISO_PIN, LORA_MOSI_PIN, LORA_SS_PIN);
    LoRa.setPins(LORA_SS_PIN, LORA_RST_PIN, LORA_DIO0_PIN);

    if (!LoRa.begin(LORA_FREQ_HZ)) {
        Serial.println("[INIT]  CRITICAL: LoRa init FAILED — system halted");
        g_loraReady = false;
        return false;
    }

    LoRa.setSpreadingFactor(LORA_SF);
    LoRa.setSignalBandwidth((long)LORA_SIGNAL_BANDWIDTH);
    LoRa.setCodingRate4(LORA_CODING_RATE);
    LoRa.setSyncWord(LORA_SYNC_WORD);
    LoRa.setPreambleLength(LORA_PREAMBLE_LENGTH);
    LoRa.setTxPower(LORA_TX_POWER_DBM);
    g_loraReady = true;

    Serial.printf("[INIT]  LoRa OK  433MHz  SF%d  sync=0x%02X  pwr=%ddBm\n",
                  LORA_SF, LORA_SYNC_WORD, LORA_TX_POWER_DBM);

#if SRIJAN_ENABLED
    // A security failure must not stop the node sensing or reboot-loop it: it just stays
    // silent on the air (the failed transmissions raise the COMM fault flag).
    if (!g_securityReady) {
        static const uint8_t keyAB[16] = SRIJAN_KEY_A_B_BYTES;
        g_securityReady = srijan_esp32_begin(&g_srijan, SRIJAN_NODE_A, keyAB, NULL);
        if (!g_securityReady) Serial.println("[INIT]  SRIJAN not ready: radio transmissions are DISABLED");
    }
#endif
    return true;
}

bool loraIsReady() {
    return g_loraReady;
}

bool transmitPacket(const MasterSensorRecord &record) {
    if (!g_loraReady) {
        Serial.println("[LORA]  Not ready — skipping TX");
        return false;
    }

#if SRIJAN_ENABLED
    if (!g_securityReady) {
        Serial.println("[LORA]  SRIJAN not ready - refusing to transmit");
        return false;
    }
    uint8_t frame[SRIJAN_MAX_FRAME];
    size_t frameLen = 0;
    SrijanResult sr = srijan_seal(&g_srijan, PACKET_SENSOR_DATA, FLAG_ACK_REQUIRED, SRIJAN_NODE_B,
                                  (const uint8_t *)&record, sizeof(record),
                                  frame, sizeof(frame), &frameLen);
    if (sr != SRIJAN_OK) {
        Serial.printf("[LORA]  SRIJAN seal failed: %s\n", srijan_result_name(sr));
        return false;
    }
    LoRa.beginPacket();
    LoRa.write(frame, frameLen);
    bool sealedOk = LoRa.endPacket();
    Serial.printf("[LORA]  TX secure boot=%lu seq=%lu size=%u bytes  %s\n",
                  (unsigned long)g_srijan.boot_id, (unsigned long)(g_srijan.next_seq - 1),
                  (unsigned)frameLen, sealedOk ? "OK" : "FAILED");
    return sealedOk;
#endif

    LoRaSensorPacket pkt;
    memset(&pkt, 0, sizeof(pkt));

    pkt.payload = record;

    pkt.header.magic_byte       = LORA_MAGIC_BYTE;
    pkt.header.protocol_version = LORA_PROTOCOL_VERSION;
    pkt.header.sender_id        = NODE_A_ADDRESS;
    pkt.header.receiver_id      = NODE_B_ADDRESS;
    pkt.header.packet_type      = PACKET_SENSOR_DATA;
    pkt.header.payload_length   = sizeof(MasterSensorRecord);
    pkt.header.flags            = FLAG_ACK_REQUIRED;
    pkt.header.sequence_id      = ++g_sequenceId;

    pkt.crc16 = crc16Modbus((const uint8_t *)&pkt,
                             sizeof(LoRaHeader) + sizeof(MasterSensorRecord));

    LoRa.beginPacket();
    LoRa.write((const uint8_t *)&pkt, sizeof(pkt));
    bool ok = LoRa.endPacket();

    Serial.printf("[LORA]  TX seq=%u  size=%d bytes  CRC=0x%04X  %s\n",
                  g_sequenceId, (int)sizeof(pkt), pkt.crc16,
                  ok ? "OK" : "FAILED");
    return ok;
}
