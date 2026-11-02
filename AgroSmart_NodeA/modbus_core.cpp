#include <Arduino.h>
#include "modbus_core.h"
#include "pins.h"
#include "config.h"
#include "crc16.h"
#include "soil_stale.h"

// ═══════════════════════════════════════════════════════════════════════════
// RS-485 / Modbus RTU — ZTS-3002-TR-ECTHNPKPH-N01 soil probe
//
// The request / reply handling follows the bench-proven sketch that first read this probe on
// this hardware (MAX485 module, RO->GPIO16, DI->GPIO17, RE+DE->GPIO4, 4800 8N1, address 1):
//   * driver on, 1 ms settle, send, flush, 4 ms (two characters at 4800 baud) so the last
//     CRC byte has fully left the line, then driver off;
//   * collect bytes until the line has been quiet for MODBUS_TIMEOUT_MS (the timer restarts on
//     every byte), stopping early as soon as a complete valid frame is in;
//   * search the bytes for the frame instead of assuming it starts at byte 0: switching the
//     MAX485 back to listening produces a stray 0x00 ahead of the reply ("00 01 03 0E ... 00"),
//     and a module that echoes the request shows "01 03 00 00 ...", whose byte count (0) never
//     matches the 14 data bytes expected, so the echo is skipped.
// ═══════════════════════════════════════════════════════════════════════════

static SoilStaleState g_soilStale;

void initModbus()
{
    soilStaleInit(&g_soilStale);
    pinMode(RE_DE_PIN, OUTPUT);
    digitalWrite(RE_DE_PIN, LOW);  // start listening
    Serial2.begin(RS485_BAUD, SERIAL_8N1, RX2_PIN, TX2_PIN);
    Serial.printf("[INIT]  RS-485 UART2  RX=%d TX=%d DE=%d  baud=%d\n", RX2_PIN, TX2_PIN, RE_DE_PIN, RS485_BAUD);
}

// Send one Modbus request with the RS-485 line turnaround described above.
static void sendRequest(const uint8_t *req, uint8_t len)
{
    while (Serial2.available()) Serial2.read();  // drop noise left on the line

    digitalWrite(RE_DE_PIN, HIGH);  // driver on (transmit)
    delay(1);
    Serial2.write(req, len);
    Serial2.flush();  // wait for the UART FIFO to empty
    delay(4);         // let the last character finish shifting out
    digitalWrite(RE_DE_PIN, LOW);  // receiver on (listen)
}

// Looks for [addr][0x03][count*2][data][CRC lo][CRC hi] anywhere in buf.
static const uint8_t *findFrame(const uint8_t *buf, uint8_t n, uint8_t addr, uint8_t count)
{
    const uint8_t frameLen = 5 + count * 2;
    for (int s = 0; s + frameLen <= n; s++) {
        const uint8_t *f = &buf[s];
        if (f[0] != addr || f[1] != 0x03 || f[2] != count * 2) continue;  // also skips an echoed request
        const uint16_t rxCrc = f[frameLen - 2] | ((uint16_t)f[frameLen - 1] << 8);
        if (rxCrc == crc16Modbus(f, frameLen - 2)) return f;
    }
    return nullptr;
}

static bool modbusRead(uint8_t addr, uint16_t startReg, uint8_t count, uint16_t *out)
{
    uint8_t req[8];
    req[0]          = addr;
    req[1]          = 0x03;
    req[2]          = (startReg >> 8) & 0xFF;
    req[3]          = startReg & 0xFF;
    req[4]          = 0x00;
    req[5]          = count;
    uint16_t reqCrc = crc16Modbus(req, 6);
    req[6]          = reqCrc & 0xFF;
    req[7]          = (reqCrc >> 8) & 0xFF;

    sendRequest(req, sizeof(req));

    uint8_t resp[64];
    uint8_t n             = 0;
    const uint8_t *frame  = nullptr;
    uint32_t lastByteMs   = millis();
    while (millis() - lastByteMs < MODBUS_TIMEOUT_MS) {
        if (!Serial2.available()) continue;
        if (n < sizeof(resp)) resp[n++] = Serial2.read();
        else Serial2.read();
        lastByteMs = millis();  // quiet-line timeout restarts on every byte
        frame      = findFrame(resp, n, addr, count);
        if (frame != nullptr) break;  // complete valid reply: no need to wait for the line to go quiet
    }

    if (frame == nullptr) {
        // Show what did arrive, so a wiring fault can be told apart from a protocol one.
        if (n == 0) {
            Serial.println("[SOIL]  no bytes received (sensor power, common GND, A/B, RO/DI/DE wiring)");
        } else {
            Serial.printf("[SOIL]  %u bytes but no valid reply:", n);
            for (uint8_t i = 0; i < n && i < 24; i++) Serial.printf(" %02X", resp[i]);
            Serial.println();
        }
        return false;
    }

    for (uint8_t i = 0; i < count; i++) out[i] = ((uint16_t)frame[3 + i * 2] << 8) | frame[4 + i * 2];
    return true;
}

bool readSoilSensor(MasterSensorRecord &r)
{
    uint16_t regs[7] = {0};
    bool ok          = modbusRead(SENSOR_MODBUS_ADDR, 0x0000, 7, regs);

    if (!ok) {
        r.health_flag |= HEALTH_NODEA_SOIL_FAULT;
        r.vwc_percent = NAN;
        r.soil_temp = r.ec = r.ph = r.nitrogen = r.phosphorus = r.potassium = NAN;
        soilStaleInit(&g_soilStale);
        Serial.println("[SOIL]  Modbus read FAILED — no response or CRC error");
        return false;
    }

    // Register map of the ZTS-3002 7-in-1 probe:
    //   0 moisture %RH x10 | 1 temperature degC x10 (signed) | 2 EC uS/cm (unscaled)
    //   3 pH x10 | 4 N mg/kg | 5 P mg/kg | 6 K mg/kg
    r.vwc_percent = regs[0] / 10.0f;
    r.soil_temp   = (int16_t)regs[1] / 10.0f;
    r.ec          = (float)regs[2];  // uS/cm, as Node B, the cloud and the display label it
    r.ph          = regs[3] / 10.0f;
    r.nitrogen    = (float)regs[4];
    r.phosphorus  = (float)regs[5];
    r.potassium   = (float)regs[6];

    if (r.vwc_percent < 0.0f || r.vwc_percent > 100.0f || r.soil_temp < -40.0f || r.soil_temp > 85.0f || r.ph < 3.0f ||
        r.ph > 10.0f) {
        r.health_flag |= HEALTH_NODEA_SOIL_FAULT;
        soilStaleInit(&g_soilStale);
        Serial.printf("[SOIL]  Sanity fail — VWC=%.1f Temp=%.1f pH=%.1f\n", r.vwc_percent, r.soil_temp, r.ph);
        return false;
    }

    // Stuck-probe check: CRC and range checks pass for a hung probe that keeps
    // answering with the same registers, so compare against recent history.
    const float values[SOIL_VALUE_COUNT] = {r.vwc_percent, r.soil_temp,  r.ec,       r.ph,
                                            r.nitrogen,    r.phosphorus, r.potassium};
    bool stale                           = soilStaleUpdate(&g_soilStale, values, SOIL_STALE_REPEATS);

    Serial.printf("[SOIL]  Moisture=%.1f%%  Temp=%.1fC  EC=%.0f uS/cm  pH=%.1f\n", r.vwc_percent, r.soil_temp, r.ec,
                  r.ph);
    Serial.printf("        N=%.0f  P=%.0f  K=%.0f  mg/kg\n", r.nitrogen, r.phosphorus, r.potassium);

    if (stale) {
        r.health_flag |= HEALTH_NODEA_SOIL_FAULT;
        Serial.printf("[SOIL]  STALE - all 7 values identical for %u+ readings; "
                      "probe may be hung. Data flagged as faulty.\n",
                      (unsigned)SOIL_STALE_REPEATS);
        return false;
    }
    return true;
}
