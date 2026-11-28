// ============================================================
// AgroSmart_BringUp_NodeA.ino — Node A soil sensor (RS-485) and GPS check
//
// Same pins as AgroSmart_NodeA/pins.h:
//   RS-485 module: RO -> GPIO16, DI -> GPIO17, DE+RE -> GPIO4
//   GPS:           module TX -> GPIO32, module RX -> GPIO13
//
// The soil test sends the same Modbus request as AgroSmart_NodeA/modbus_core.cpp
// (function 03, 7 registers from 0x0000) at several baud rates and addresses and
// prints what comes back, byte by byte. That tells the faults apart:
//   no bytes at all     -> sensor not powered, DE/RE, RO/DI or A/B wiring
//   bytes, CRC wrong    -> wrong baud rate, or A/B swapped / noisy line
//   valid reply         -> working: the baud and address that answered are shown
//
// Serial Monitor 115200 baud. Type a letter and press Enter:
//   s  soil test again (baud 4800/9600/2400/19200, addresses 1, 2, 3, 255)
//   f  full address scan 1..247 at 4800 and 9600 (takes about 4 minutes)
//   g  GPS check (5 s of raw data)
//   r  live soil readings every 2 s, on/off (uses the baud/address that last answered,
//      4800 / 1 until then: the ZTS-3002 default)
//
// Sensor fitted: ZTS-3002-TR-ECTHNPKPH-N01, 4.5-30 V.
//   brown = power +, black = power - (and ESP32 GND), yellow = 485A, blue = 485B
// ============================================================

#include <Arduino.h>

static const int RE_DE_PIN  = 4;
static const int RX2_PIN    = 16;
static const int TX2_PIN    = 17;
static const int GPS_RX_PIN = 32;
static const int GPS_TX_PIN = 13;

static const uint32_t GPS_BAUD   = 9600;
static const uint32_t TIMEOUT_MS = 500;  // same reply timeout as the Node A firmware
static const uint32_t LIVE_MS    = 2000;

// Baud and address used by the live readings: the last pair that gave a valid reply.
static uint32_t g_liveBaud = 4800;
static uint8_t g_liveAddr  = 1;
static bool g_live         = false;

static uint16_t crc16Modbus(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (uint8_t j = 0; j < 8; j++) crc = (crc & 0x0001) ? (crc >> 1) ^ 0xA001 : (crc >> 1);
    }
    return crc;
}

// Reply kinds. Plain ints, not an enum: the Arduino builder writes function
// prototypes above the first type definition, so an enum return type would not compile.
static const int REPLY_NONE    = 0;
static const int REPLY_GARBLED = 1;
static const int REPLY_OK      = 2;

// One Modbus request; prints the raw reply. Returns what kind of reply came back.
static int tryRead(uint32_t baud, uint8_t addr, bool quiet)
{
    Serial2.updateBaudRate(baud);
    delay(20);

    uint8_t req[8] = {addr, 0x03, 0x00, 0x00, 0x00, 0x07, 0, 0};
    const uint16_t c = crc16Modbus(req, 6);
    req[6]           = c & 0xFF;
    req[7]           = c >> 8;

    while (Serial2.available()) Serial2.read();
    digitalWrite(RE_DE_PIN, HIGH);  // transmit
    delayMicroseconds(100);
    Serial2.write(req, 8);
    Serial2.flush();
    delayMicroseconds(11UL * 1000000UL / baud);  // let the last byte fully leave before switching
    digitalWrite(RE_DE_PIN, LOW);                 // receive

    const uint8_t expected = 5 + 7 * 2;
    uint8_t resp[64];
    uint8_t n         = 0;
    const uint32_t t0 = millis();
    while (millis() - t0 < TIMEOUT_MS && n < sizeof(resp)) {
        if (Serial2.available()) resp[n++] = Serial2.read();
    }

    // Search the reply for the frame: the MAX485 often adds a stray 0x00 before it when it
    // switches to listening (same handling as AgroSmart_NodeA/modbus_core.cpp).
    int kind          = (n > 0) ? REPLY_GARBLED : REPLY_NONE;
    const uint8_t *fr = resp;
    for (int s = 0; s + expected <= n; s++) {
        const uint8_t *f = &resp[s];
        if (f[0] != addr || f[1] != 0x03 || f[2] != 14) continue;
        if ((f[expected - 2] | ((uint16_t)f[expected - 1] << 8)) != crc16Modbus(f, expected - 2)) continue;
        kind = REPLY_OK;
        fr   = f;
        break;
    }
    if (quiet && kind == REPLY_NONE) return kind;

    Serial.printf("  baud %5lu  addr %3u : ", (unsigned long)baud, addr);
    if (kind == REPLY_NONE) {
        Serial.println("no reply");
        return kind;
    }
    Serial.printf("%u bytes:", n);
    for (uint8_t i = 0; i < n && i < 24; i++) Serial.printf(" %02X", resp[i]);
    if (kind == REPLY_GARBLED) {
        Serial.println("  <- bytes arrive but are not a valid reply");
        return kind;
    }
    Serial.println("  <- VALID");
    uint16_t r[7];
    for (int i = 0; i < 7; i++) r[i] = ((uint16_t)fr[3 + i * 2] << 8) | fr[4 + i * 2];
    Serial.printf("     VWC=%.1f%%  Temp=%.1fC  EC=%.1f  pH=%.1f  N=%u P=%u K=%u\n", r[0] / 10.0f,
                  (int16_t)r[1] / 10.0f, r[2] / 10.0f, r[3] / 10.0f, r[4], r[5], r[6]);
    return kind;
}

static void soilTest()
{
    static const uint32_t bauds[] = {4800, 9600, 2400, 19200};
    static const uint8_t addrs[]  = {1, 2, 3, 255};
    Serial.println("Soil sensor test (Node A firmware uses baud 4800, address 1):");
    int ok = 0, garbled = 0;
    for (uint32_t b : bauds) {
        for (uint8_t a : addrs) {
            const int k = tryRead(b, a, false);
            if (k == REPLY_OK) {
                if (ok == 0) {
                    g_liveBaud = b;
                    g_liveAddr = a;
                }
                ok++;
            }
            if (k == REPLY_GARBLED) garbled++;
        }
    }
    Serial.println();
    if (ok > 0) {
        Serial.println("RESULT: the sensor answers. If the VALID line is not baud 4800 / address 1,");
        Serial.println("        set RS485_BAUD and SENSOR_MODBUS_ADDR in AgroSmart_NodeA/config.h to match.");
    } else if (garbled > 0) {
        Serial.println("RESULT: bytes arrive but none is a valid reply -> wrong baud for this sensor, or A/B swapped / noisy.");
        Serial.println("        Swap A and B and run 's' again.");
    } else {
        Serial.println("RESULT: total silence -> check, in this order:");
        Serial.println("        1. sensor power (most need 5-30 V, often 12 V; 3.3 V is too low)");
        Serial.println("        2. sensor power minus joined to ESP32 GND");
        Serial.println("        3. RS-485 module: RO -> GPIO16, DI -> GPIO17, DE and RE joined -> GPIO4, VCC, GND");
        Serial.println("        4. A and B: swap them and run 's' again");
    }
    Serial2.updateBaudRate(4800);
    Serial.println();
}

static void fullScan()
{
    Serial.println("Full address scan 1..247 at 4800 and 9600 (only replies are printed)...");
    int found = 0;
    for (uint32_t b : {4800UL, 9600UL}) {
        for (int a = 1; a <= 247; a++) {
            if (tryRead(b, (uint8_t)a, true) != REPLY_NONE) found++;
        }
        Serial.printf("  baud %lu done\n", (unsigned long)b);
    }
    Serial.println(found ? "Scan done: see the replies above.\n" : "Scan done: no address answered.\n");
    Serial2.updateBaudRate(4800);
}

static void gpsCheck()
{
    Serial.println("GPS check: 5 s of raw data from GPIO32 at 9600 baud:");
    while (Serial1.available()) Serial1.read();
    uint32_t bytes = 0, lines = 0;
    bool printed   = false;
    String line;
    const uint32_t t0 = millis();
    while (millis() - t0 < 5000) {
        while (Serial1.available()) {
            const char ch = (char)Serial1.read();
            bytes++;
            if (ch == '\n') {
                lines++;
                if (!printed && line.startsWith("$")) {
                    Serial.printf("  first sentence: %s\n", line.c_str());
                    printed = true;
                }
                line = "";
            } else if (ch != '\r' && line.length() < 100) {
                line += ch;
            }
        }
    }
    Serial.printf("  %lu bytes, %lu lines\n", (unsigned long)bytes, (unsigned long)lines);
    if (bytes == 0) {
        Serial.println("  RESULT: nothing at all -> GPS not fitted, not powered, or its TX not on GPIO32\n");
    } else if (!printed) {
        Serial.println("  RESULT: data but no NMEA sentences -> wrong baud rate (some modules use 4800 or 38400)\n");
    } else {
        Serial.println("  RESULT: GPS talking. A fix takes a few minutes outdoors or at a window.\n");
    }
}

void setup()
{
    Serial.begin(115200);
    delay(500);
    pinMode(RE_DE_PIN, OUTPUT);
    digitalWrite(RE_DE_PIN, LOW);
    Serial2.begin(4800, SERIAL_8N1, RX2_PIN, TX2_PIN);
    Serial1.begin(GPS_BAUD, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);

    Serial.println("\n=== Node A check: soil sensor (RS-485) and GPS ===");
    Serial.println("s = soil test   f = full address scan   g = GPS check   r = live readings on/off\n");
    delay(3000);  // give a sensor that powered up with the ESP32 time to start
    soilTest();
    gpsCheck();

    // Live readings start by themselves: while wiring is being fixed, every line shows
    // at once whether the sensor answers.
    g_live = true;
    Serial.printf("Live readings every %lu s at baud %lu, address %u (type r to stop):\n", (unsigned long)(LIVE_MS / 1000),
                  (unsigned long)g_liveBaud, g_liveAddr);
}

void loop()
{
    static uint32_t lastLiveMs = 0;
    if (g_live && millis() - lastLiveMs >= LIVE_MS) {
        lastLiveMs = millis();
        tryRead(g_liveBaud, g_liveAddr, false);
    }

    if (!Serial.available()) return;
    const char c = (char)Serial.read();
    if (c == 's') soilTest();
    else if (c == 'f') fullScan();
    else if (c == 'g') gpsCheck();
    else if (c == 'r') {
        g_live = !g_live;
        Serial.println(g_live ? "Live readings ON" : "Live readings OFF");
    }
}
