// ═══════════════════════════════════════════════════════════════════════════
// AgroSmart Node B - hardware bring-up and wiring check
//
// Flash this INSTEAD of the Node B firmware the first time the boards are wired. It does
// no irrigation, no WiFi and no radio traffic beyond one low-power test packet. It checks
// every connection in docs/hardware/system-wiring.md and prints PASS / FAIL / WARN with a hint.
//
//   Serial monitor: 115200 baud. Tests run automatically at start. Then send:
//     a  run everything again          c  scan both I2C buses
//     l  status LED test (5 LEDs)      i  flip LED polarity and re-run the test
//     r  rain gauge                    s  SD card
//     o  LoRa radio (low power!)       p  Pico link (jumper GPIO16-GPIO17 for a loopback test)
//
// ATTACH THE LORA ANTENNA BEFORE POWER. The LoRa test transmits one packet at the minimum power.
//
// Pin numbers below must equal AgroSmart_NodeB/pins.h (tests/test_bringup_pins.py checks it).
// ═══════════════════════════════════════════════════════════════════════════

#include <Arduino.h>
#include <stdarg.h>
#include <Wire.h>
#include <SPI.h>
#include <SD.h>
#include <LoRa.h>
#include <RTClib.h>
#include <Adafruit_BMP280.h>
#include "DFRobot_RainfallSensor.h"

// ── pins (mirror of pins.h) ─────────────────────────────────────────────────
#define LORA_SCK_PIN  18
#define LORA_MISO_PIN 19
#define LORA_MOSI_PIN 23
#define LORA_CS_PIN   5
#define LORA_RST_PIN  4
#define LORA_IRQ_PIN  35
#define SD_SCK_PIN    14
#define SD_MISO_PIN   26
#define SD_MOSI_PIN   13
#define SD_CS_PIN     27
#define I2C0_SDA_PIN  21
#define I2C0_SCL_PIN  22
#define I2C1_SDA_PIN  33
#define I2C1_SCL_PIN  32
#define RAIN_I2C_ADDR 0x1D
#define PILINK_TX_PIN 17
#define PILINK_RX_PIN 16
#define PILINK_BAUD   115200

#define PCA9685_ADDR 0x40
#define RTC_ADDR     0x68

// ── result bookkeeping ──────────────────────────────────────────────────────
enum Verdict { V_PASS, V_WARN, V_FAIL, V_SKIP };
struct Result {
    const char *name;
    Verdict v;
    char note[96];
};
static Result g_results[16];
static int g_nResults   = 0;
static bool g_ledInvert = true;  // true = sink wiring: anode to 5 V, pin LOW lights the LED (config.h default)

static void report(const char *name, Verdict v, const char *fmt, ...)
{
    Result &r = g_results[g_nResults < 16 ? g_nResults++ : 15];
    r.name    = name;
    r.v       = v;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(r.note, sizeof(r.note), fmt, ap);
    va_end(ap);
    static const char *TAG[] = {"PASS", "WARN", "FAIL", "SKIP"};
    Serial.printf("  [%s] %-22s %s\n", TAG[v], name, r.note);
}

static void clearResult(const char *name)
{  // re-running a test replaces its old line
    for (int i = 0; i < g_nResults; i++) {
        if (strcmp(g_results[i].name, name) == 0) {
            for (int j = i; j < g_nResults - 1; j++) g_results[j] = g_results[j + 1];
            g_nResults--;
            return;
        }
    }
}

// ── I2C helpers ─────────────────────────────────────────────────────────────
static bool busStarted0 = false, busStarted1 = false;

static void startBuses()
{
    if (!busStarted0) {
        Wire.begin(I2C0_SDA_PIN, I2C0_SCL_PIN, 100000);
        busStarted0 = true;
    }
    if (!busStarted1) {
        Wire1.begin(I2C1_SDA_PIN, I2C1_SCL_PIN, 100000);
        busStarted1 = true;
    }
}

static bool ack(TwoWire &w, uint8_t addr)
{
    w.beginTransmission(addr);
    return w.endTransmission() == 0;
}

static int readReg(TwoWire &w, uint8_t addr, uint8_t reg)
{
    w.beginTransmission(addr);
    w.write(reg);
    if (w.endTransmission(false) != 0) return -1;
    if (w.requestFrom((int)addr, 1) != 1) return -1;
    return w.read();
}

// Idle level of a bus line BEFORE the bus is started. Both lines must read HIGH (pull-ups present,
// nothing shorted to ground). Called once at the very start.
static void checkIdleLevels()
{
    struct {
        const char *n;
        int pin;
    } lines[]     = {{"I2C-0 SDA", I2C0_SDA_PIN},
                     {"I2C-0 SCL", I2C0_SCL_PIN},
                     {"I2C-1 SDA", I2C1_SDA_PIN},
                     {"I2C-1 SCL", I2C1_SCL_PIN}};
    bool bad      = false;
    char note[96] = "";
    for (auto &l : lines) {
        pinMode(l.pin, INPUT);
        delay(5);
        if (digitalRead(l.pin) == LOW) {
            bad = true;
            snprintf(note + strlen(note), sizeof(note) - strlen(note), "%s low; ", l.n);
        }
    }
    if (bad)
        report("I2C idle levels", V_FAIL, "%sshort to GND or no pull-up", note);
    else
        report("I2C idle levels", V_PASS, "all four lines idle HIGH");
}

static void scanBus(TwoWire &w, const char *label, uint8_t *found, int *nfound)
{
    *nfound = 0;
    Serial.printf("  %s devices:", label);
    for (uint8_t a = 1; a < 127; a++) {
        if (ack(w, a)) {
            Serial.printf(" 0x%02X", a);
            if (*nfound < 16) found[(*nfound)++] = a;
        }
    }
    if (*nfound == 0) Serial.print(" none");
    Serial.println();
}

static bool has(const uint8_t *list, int n, uint8_t a)
{
    for (int i = 0; i < n; i++)
        if (list[i] == a) return true;
    return false;
}

static void testI2cScan()
{
    startBuses();
    uint8_t f0[16], f1[16];
    int n0, n1;
    scanBus(Wire, "I2C-0 (21/22)", f0, &n0);
    scanBus(Wire1, "I2C-1 (33/32)", f1, &n1);

    clearResult("I2C-0 devices");
    bool rtc = has(f0, n0, RTC_ADDR);
    bool bmp = has(f0, n0, 0x76) || has(f0, n0, 0x77);
    if (rtc && bmp)
        report("I2C-0 devices", has(f0, n0, 0x76) ? V_PASS : V_WARN,
               has(f0, n0, 0x76) ? "DS3231 0x68 and pressure sensor 0x76"
                                 : "DS3231 ok; pressure sensor at 0x77 (firmware uses 0x76)");
    else
        report("I2C-0 devices", V_FAIL, "%s%s", rtc ? "" : "no DS3231 (0x68); ",
               bmp ? "" : "no pressure sensor (0x76/0x77)");

    clearResult("I2C-1 devices");
    bool pca  = has(f1, n1, PCA9685_ADDR);
    bool rain = has(f1, n1, RAIN_I2C_ADDR);
    if (pca && rain)
        report("I2C-1 devices", V_PASS, "PCA9685 0x40 and rain gauge 0x1D");
    else
        report("I2C-1 devices", V_FAIL, "%s%s", pca ? "" : "no PCA9685 (0x40); ",
               rain ? "" : "no rain gauge (0x1D): mode switch on I2C? SDA/SCL swapped?");
}

// ── pressure sensor ─────────────────────────────────────────────────────────
static void testPressureSensor()
{
    clearResult("Pressure sensor");
    startBuses();
    uint8_t addr = ack(Wire, 0x76) ? 0x76 : (ack(Wire, 0x77) ? 0x77 : 0);
    if (!addr) {
        report("Pressure sensor", V_FAIL, "nothing at 0x76/0x77");
        return;
    }

    int idBmp3 = readReg(Wire, addr, 0x00);  // BMP388/BMP390 chip id register
    int idBmp2 = readReg(Wire, addr, 0xD0);  // BMP280/BME280 chip id register
    Serial.printf("  chip id reg 0x00 = 0x%02X, reg 0xD0 = 0x%02X\n", idBmp3 & 0xFF, idBmp2 & 0xFF);

    if (idBmp2 == 0x58 || idBmp2 == 0x57 || idBmp2 == 0x56) {
        Adafruit_BMP280 bmp(&Wire);
        if (bmp.begin(addr)) {
            report("Pressure sensor", V_PASS, "BMP280 at 0x%02X: %.1f C, %.1f hPa (firmware-compatible)", addr,
                   bmp.readTemperature(), bmp.readPressure() / 100.0f);
        } else {
            report("Pressure sensor", V_FAIL, "BMP280 id seen but the driver could not start it");
        }
    } else if (idBmp3 == 0x60 && idBmp2 != 0x60) {
        report("Pressure sensor", V_FAIL, "this is a BMP390: the firmware needs the BMP3xx driver");
    } else if (idBmp3 == 0x50) {
        report("Pressure sensor", V_FAIL, "this is a BMP388: the firmware needs the BMP3xx driver");
    } else if (idBmp2 == 0x60) {
        report("Pressure sensor", V_WARN, "BME280 (has humidity): works with the BMP280 driver, humidity unused");
    } else {
        report("Pressure sensor", V_FAIL, "unknown chip id 0x%02X/0x%02X", idBmp3 & 0xFF, idBmp2 & 0xFF);
    }
}

// ── RTC ─────────────────────────────────────────────────────────────────────
static void testRtc()
{
    clearResult("DS3231 RTC");
    startBuses();
    RTC_DS3231 rtc;
    if (!rtc.begin(&Wire)) {
        report("DS3231 RTC", V_FAIL, "not found at 0x68");
        return;
    }
    DateTime now = rtc.now();
    float t      = rtc.getTemperature();
    Serial.printf("  RTC time %04d-%02d-%02d %02d:%02d:%02d, chip temperature %.1f C, lostPower=%d\n", now.year(),
                  now.month(), now.day(), now.hour(), now.minute(), now.second(), t, (int)rtc.lostPower());
    if (t < -10 || t > 70)
        report("DS3231 RTC", V_FAIL, "temperature register reads %.1f C: bad data", t);
    else if (rtc.lostPower())
        report("DS3231 RTC", V_WARN, "answers, but time was lost: fit/replace the CR2032 and set the time");
    else
        report("DS3231 RTC", V_PASS, "time %02d:%02d:%02d, %.1f C", now.hour(), now.minute(), now.second(), t);
}

// ── rain gauge ──────────────────────────────────────────────────────────────
static void testRain()
{
    clearResult("Rain gauge SEN0575");
    startBuses();
    DFRobot_RainfallSensor_I2C rain(&Wire1);
    if (!rain.begin()) {
        report("Rain gauge SEN0575", V_FAIL, "no answer at 0x1D on I2C-1 (mode switch = I2C? SDA/SCL?)");
        return;
    }
    Serial.printf("  firmware %s, PID 0x%04lX, VID 0x%04lX\n", rain.getFirmwareVersion().c_str(),
                  (unsigned long)rain.pid, (unsigned long)rain.vid);
    Serial.printf("  tips so far: %lu, working time %.2f h, cumulative %.2f mm, last 24 h %.2f mm\n",
                  (unsigned long)rain.getRawData(), rain.getSensorWorkingTime(), rain.getRainfall(),
                  rain.getRainfall((uint8_t)24));
    report("Rain gauge SEN0575", V_PASS, "answers; tip the bucket by hand and press r: the tip count must rise");
}

// ── PCA9685 and status LEDs ────────────────────────────────────────────────────
static void pcaWrite(uint8_t reg, uint8_t val)
{
    Wire1.beginTransmission(PCA9685_ADDR);
    Wire1.write(reg);
    Wire1.write(val);
    Wire1.endTransmission();
}

static void pcaChannel(uint8_t ch, uint16_t duty)
{  // 0..4095, 4096 = fully on
    if (g_ledInvert) duty = 4095 - duty;
    uint8_t base = 0x06 + 4 * ch;
    Wire1.beginTransmission(PCA9685_ADDR);
    Wire1.write(base);
    if (duty >= 4095) {
        Wire1.write((uint8_t)0x00);
        Wire1.write((uint8_t)0x10);
        Wire1.write((uint8_t)0x00);
        Wire1.write((uint8_t)0x00);
    }  // full on
    else if (duty == 0) {
        Wire1.write((uint8_t)0x00);
        Wire1.write((uint8_t)0x00);
        Wire1.write((uint8_t)0x00);
        Wire1.write((uint8_t)0x10);
    }  // full off
    else {
        Wire1.write((uint8_t)0x00);
        Wire1.write((uint8_t)0x00);
        Wire1.write((uint8_t)(duty & 0xFF));
        Wire1.write((uint8_t)(duty >> 8));
    }
    Wire1.endTransmission();
}

static bool pcaInit()
{
    startBuses();
    if (!ack(Wire1, PCA9685_ADDR)) return false;
    pcaWrite(0x00, 0x10);  // MODE1: sleep (needed to change the prescaler)
    pcaWrite(0xFE, 5);     // PRE_SCALE: 25 MHz / (4096 * 1000 Hz) - 1 = ~5 -> 1 kHz
    pcaWrite(0x01, 0x04);  // MODE2: totem-pole outputs
    pcaWrite(0x00, 0x20);  // MODE1: wake, auto-increment
    delay(5);
    pcaWrite(0x00, 0xA0);  // restart
    return true;
}

static void allLedsOff()
{
    for (uint8_t c = 0; c < 5; c++) pcaChannel(c, 0);
}

static void testLeds()
{
    clearResult("Status LEDs (PCA9685)");
    if (!pcaInit()) {
        report("Status LEDs (PCA9685)", V_FAIL, "PCA9685 not found at 0x40");
        return;
    }
    Serial.printf("  Polarity assumed: %s. Watch the five LEDs, one at a time.\n",
                  g_ledInvert ? "SINK (anode to 5 V, pin LOW = lit)" : "SOURCE (pin HIGH = lit)");
    // Channel order = LedChannel in AgroSmart_NodeB/led_logic.h.
    static const char *NAME[5] = {"GREEN (NODE B)", "RED (FAULT)", "BLUE (NODE A)", "WHITE (NODE C)",
                                  "YELLOW (ATTENTION)"};
    for (uint8_t ch = 0; ch < 5; ch++) {
        allLedsOff();
        pcaChannel(ch, 4095);
        Serial.printf("    channel %u should light only: %s\n", ch, NAME[ch]);
        delay(1000);
    }
    allLedsOff();
    for (uint8_t ch = 0; ch < 5; ch++) pcaChannel(ch, 1200);
    Serial.println("    all five LEDs dim for 1.5 s");
    delay(1500);
    allLedsOff();
    Serial.println("  Did each step light exactly the LED named, in that colour?");
    Serial.println("  If every LED EXCEPT the named one lit, the polarity is wrong: send 'i' to flip it and repeat.");
    Serial.println(
        "  If a wrong LED lit, that LED is on another channel: check the harness (docs/hardware/system-wiring.md).");
    Serial.println("  In a dark room, check that no LED glows faintly while it should be off.");
    report("Status LEDs (PCA9685)", V_WARN, "ran; judge the LEDs yourself (polarity: %s)",
           g_ledInvert ? "sink" : "source");
}

// ── SD card ─────────────────────────────────────────────────────────────────
static void testSd()
{
    clearResult("SD card");
    static SPIClass hspi(HSPI);  // must outlive the SD mount
    hspi.begin(SD_SCK_PIN, SD_MISO_PIN, SD_MOSI_PIN, SD_CS_PIN);
    SD.end();
    if (!SD.begin(SD_CS_PIN, hspi, 4000000)) {
        report("SD card", V_FAIL, "mount failed: card inserted? FAT32? CS=27 MISO=26 SCK=14 MOSI=13");
        return;
    }
    uint64_t mb         = SD.cardSize() / (1024ULL * 1024ULL);
    const bool oversize = (mb > 33000ULL);  // the robu module is rated for SDHC up to 32 GB
    File f              = SD.open("/bringup.tmp", FILE_WRITE);
    if (!f) {
        report("SD card", V_FAIL, "mounted (%llu MB) but cannot create a file", (unsigned long long)mb);
        return;
    }
    f.print("agrosmart-bringup");
    f.close();
    f           = SD.open("/bringup.tmp");
    String back = f ? f.readString() : String();
    if (f) f.close();
    SD.remove("/bringup.tmp");
    bool profile = SD.exists("/farm_profile.json");
    if (back != "agrosmart-bringup") {
        report("SD card", V_FAIL, "write/read-back mismatch");
        return;
    }
    report("SD card", (profile && !oversize) ? V_PASS : V_WARN, "%llu MB, write+read ok, farm_profile.json %s%s",
           (unsigned long long)mb, profile ? "present" : "MISSING from the card root",
           oversize ? "; card is over 32 GB, module rated for SDHC up to 32 GB" : "");
    SD.end();
}

// ── LoRa ────────────────────────────────────────────────────────────────────
static volatile bool g_txDone = false;
static void onTxDone()
{
    g_txDone = true;
}

static void testLora()
{
    clearResult("LoRa SX1278");
    SPI.begin(LORA_SCK_PIN, LORA_MISO_PIN, LORA_MOSI_PIN, LORA_CS_PIN);
    LoRa.setPins(LORA_CS_PIN, LORA_RST_PIN, LORA_IRQ_PIN);
    if (!LoRa.begin(433E6)) {
        report("LoRa SX1278", V_FAIL, "no SX1278 (version register != 0x12): SPI wires, RST (GPIO4), 3.3 V?");
        return;
    }
    LoRa.setSpreadingFactor(9);
    LoRa.setSignalBandwidth(125000);
    LoRa.setTxPower(2);  // minimum: safe even with no antenna for one packet
    g_txDone = false;
    LoRa.onTxDone(onTxDone);  // arms the DIO0 interrupt on GPIO35
    LoRa.beginPacket();
    LoRa.print("BRINGUP");
    LoRa.endPacket(true);  // async: DIO0 must go high when done
    uint32_t t0 = millis();
    while (!g_txDone && millis() - t0 < 2500) delay(5);
    bool dio0 = g_txDone;
    LoRa.receive();
    delay(150);
    int rssi = LoRa.rssi();
    Serial.printf("  idle noise floor RSSI = %d dBm (typically -95 to -125 with the antenna fitted)\n", rssi);
    if (!dio0)
        report("LoRa SX1278", V_FAIL, "SPI ok, but DIO0 never fired: check the DIO0 wire to GPIO35");
    else if (rssi > -60 || rssi < -140)
        report("LoRa SX1278", V_WARN, "SPI+DIO0 ok; RSSI %d dBm looks odd (antenna?)", rssi);
    else
        report("LoRa SX1278", V_PASS, "SPI, reset and DIO0 ok; noise floor %d dBm", rssi);
    LoRa.sleep();
}

// ── Pico link ───────────────────────────────────────────────────────────────
static void testPico()
{
    clearResult("Pico UART link");
    Serial2.begin(PILINK_BAUD, SERIAL_8N1, PILINK_RX_PIN, PILINK_TX_PIN);
    delay(20);
    while (Serial2.available()) Serial2.read();
    Serial2.print("AGRO-PING");
    Serial2.flush();
    delay(150);
    String got;
    while (Serial2.available()) got += (char)Serial2.read();
    if (got.indexOf("AGRO-PING") >= 0) {
        report("Pico UART link", V_PASS, "loopback echo received: GPIO16/17 and the pins work (jumper fitted?)");
    } else if (got.length() > 0) {
        report("Pico UART link", V_PASS, "%u bytes arrived from the Pico: RX wire alive", (unsigned)got.length());
    } else {
        report("Pico UART link", V_WARN,
               "silent: normal if the Pico is not sending. Jumper GPIO16-GPIO17 and press p to prove the pins");
    }
}

// ── driver ──────────────────────────────────────────────────────────────────
static void summary()
{
    int pass = 0, warn = 0, fail = 0;
    Serial.println("\n================ SUMMARY ================");
    static const char *TAG[] = {"PASS", "WARN", "FAIL", "SKIP"};
    for (int i = 0; i < g_nResults; i++) {
        Serial.printf(" [%s] %-22s %s\n", TAG[g_results[i].v], g_results[i].name, g_results[i].note);
        if (g_results[i].v == V_PASS)
            pass++;
        else if (g_results[i].v == V_WARN)
            warn++;
        else if (g_results[i].v == V_FAIL)
            fail++;
    }
    Serial.printf("=========== %d pass, %d warn, %d FAIL ===========\n", pass, warn, fail);
    Serial.println("Send: a=all  c=scan  l=LEDs  i=flip LED polarity  r=rain  s=SD  o=LoRa  p=Pico");
}

static void runAll()
{
    g_nResults = 0;
    Serial.println("\n--- Node B bring-up ---");
    checkIdleLevels();
    testI2cScan();
    testPressureSensor();
    testRtc();
    testRain();
    testSd();
    testLora();
    testPico();
    testLeds();
    summary();
}

void setup()
{
    Serial.begin(115200);
    uint32_t t0 = millis();
    while (!Serial && millis() - t0 < 3000) delay(10);
    delay(300);
    Serial.println("\nAgroSmart Node B bring-up. Antenna fitted? Starting in 2 s...");
    delay(2000);
    runAll();
}

void loop()
{
    if (!Serial.available()) {
        delay(20);
        return;
    }
    char c = (char)Serial.read();
    switch (c) {
        case 'a': runAll(); break;
        case 'c':
            Serial.println();
            testI2cScan();
            summary();
            break;
        case 'l':
            Serial.println();
            testLeds();
            summary();
            break;
        case 'i':
            g_ledInvert = !g_ledInvert;
            Serial.println();
            testLeds();
            summary();
            break;
        case 'r':
            Serial.println();
            testRain();
            summary();
            break;
        case 's':
            Serial.println();
            testSd();
            summary();
            break;
        case 'o':
            Serial.println();
            testLora();
            summary();
            break;
        case 'p':
            Serial.println();
            testPico();
            summary();
            break;
        default: break;
    }
}
