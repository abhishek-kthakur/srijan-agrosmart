// ============================================================
// AgroSmart_BringUp_NodeC_Current.ino — ESP32 + pump relay + ACS712 test
//
// Wiring (same pins as AgroSmart_NodeC/pins.h):
//   Relay IN1            -> GPIO25 (active-LOW: LOW = pump on)
//   ACS712 OUT -> 9.76k -> GPIO35 node, GPIO35 node -> 11.65k -> GND
//   Relay1 NO -> ACS712 IP+ ; ACS712 IP- -> pump red (+)
//
// At start-up, with the pump off, it measures the sensor's zero level.
// Then, twice a second, it prints the pump current. It prints the current
// for all three ACS712 versions (5 A, 20 A, 30 A), because the chip text
// is easy to misread. The pump is rated 3.5 A, so the version that shows
// about 3-4 A while it runs is most likely the one fitted.
//
// Serial Monitor 115200 baud. Type a letter and press Enter:
//   p  pump ON (ends by itself after PUMP_MAX_MS)    x  pump OFF
//   z  measure the zero level again (pump must be off)
// ============================================================

#include <Arduino.h>

static const int PUMP_RELAY_PIN = 25;
static const int ACS712_PIN     = 35;

static const float DIVIDER_SCALE   = 0.544138f;  // R2/(R1+R2), 9.76k over 11.65k, as in AgroSmart_NodeC/config.h
static const uint32_t PUMP_MAX_MS  = 15000;      // pump switches itself off after this
static const uint32_t PRINT_MS     = 500;
static const int ZERO_SAMPLES      = 64;

// Sensitivity of each ACS712 version, in millivolts per amp at the sensor's OUT pin.
static const float MV_PER_A_5A  = 185.0f;
static const float MV_PER_A_20A = 100.0f;
static const float MV_PER_A_30A = 66.0f;

static float g_zeroSensorMv = 0.0f;  // sensor OUT at zero current, in the sensor's own scale (about 2500 mV)
static bool g_pumpOn        = false;
static uint32_t g_pumpOnMs  = 0;
static uint8_t g_negCount   = 0;
static uint8_t g_flatCount  = 0;

// Sensor OUT voltage in mV, undoing the divider: the ESP32 pin sees about 60 % of it.
static float readSensorMv()
{
    uint32_t sum = 0;
    for (int i = 0; i < 16; i++) sum += analogReadMilliVolts(ACS712_PIN);
    return (sum / 16.0f) / DIVIDER_SCALE;
}

static void setPump(bool on)
{
    digitalWrite(PUMP_RELAY_PIN, on ? LOW : HIGH);
    g_pumpOn    = on;
    g_pumpOnMs  = millis();
    g_negCount  = 0;
    g_flatCount = 0;
    Serial.println(on ? "\n[PUMP] ON\n" : "\n[PUMP] OFF\n");
}

static void measureZero()
{
    if (g_pumpOn) {
        Serial.println("Switch the pump off (x) before measuring the zero level.");
        return;
    }
    delay(300);  // let the motor stop and the sensor settle
    float sum = 0.0f;
    for (int i = 0; i < ZERO_SAMPLES; i++) {
        sum += readSensorMv();
        delay(5);
    }
    g_zeroSensorMv     = sum / ZERO_SAMPLES;
    const float pinMv  = g_zeroSensorMv * DIVIDER_SCALE;
    Serial.printf("Zero level: sensor OUT %.0f mV (pin 35 sees %.0f mV)\n", g_zeroSensorMv, pinMv);
    if (pinMv < 300) {
        Serial.println("  NO SIGNAL: ACS712 OUT not reaching pin 35, or the ACS712 has no 5 V on VCC");
    } else if (pinMv < 2500.0f * DIVIDER_SCALE - 400.0f || pinMv > 2500.0f * DIVIDER_SCALE + 200.0f) {
        // (the low side is wider: on USB power the sensor rests at about 2.1-2.3 V, half its supply)
        Serial.printf("  WRONG: expected about %.0f mV on pin 35 (sensor about 2500 mV).\n", 2500.0f * DIVIDER_SCALE);
        Serial.println("  Check: 11.65k from pin 35 row to GND, 9.76k from OUT row to pin 35 row, ACS712 VCC = 5 V.");
    } else {
        Serial.println("  OK");
    }
    Serial.println();
}

void setup()
{
    // Pump off before the pin becomes an output, then again after.
    digitalWrite(PUMP_RELAY_PIN, HIGH);
    pinMode(PUMP_RELAY_PIN, OUTPUT);
    digitalWrite(PUMP_RELAY_PIN, HIGH);

    Serial.begin(115200);
    delay(500);
    analogReadResolution(12);
    pinMode(ACS712_PIN, INPUT);

    Serial.println("\n=== Node C: pump + ACS712 current test (pump OFF at start) ===");
    Serial.printf("p = pump ON (stops by itself after %lu s)   x = pump OFF   z = zero again\n\n",
                  (unsigned long)(PUMP_MAX_MS / 1000));
    measureZero();
}

void loop()
{
    while (Serial.available()) {
        const char c = (char)Serial.read();
        if (c == 'p') {
            if (!g_pumpOn) setPump(true);
        } else if (c == 'z') {
            measureZero();
        } else if (c != '\r' && c != '\n' && c != ' ') {
            if (g_pumpOn) setPump(false);
        }
    }

    if (g_pumpOn && millis() - g_pumpOnMs >= PUMP_MAX_MS) {
        Serial.printf("[PUMP] %lu s test time over", (unsigned long)(PUMP_MAX_MS / 1000));
        setPump(false);
    }

    static uint32_t lastPrintMs = 0;
    if (millis() - lastPrintMs < PRINT_MS) return;
    lastPrintMs = millis();

    const float deltaMv = readSensorMv() - g_zeroSensorMv;
    Serial.printf("%s  change %+6.0f mV | current if 30A module %5.2f A | 20A %5.2f A | 5A %5.2f A\n",
                  g_pumpOn ? "PUMP ON " : "pump off", deltaMv, deltaMv / MV_PER_A_30A, deltaMv / MV_PER_A_20A,
                  deltaMv / MV_PER_A_5A);

    // Judge the wiring once the pump has been running for a second (start-up surge over).
    if (g_pumpOn && millis() - g_pumpOnMs > 1000) {
        g_negCount  = (deltaMv < -40.0f) ? g_negCount + 1 : 0;
        g_flatCount = (deltaMv > -40.0f && deltaMv < 40.0f) ? g_flatCount + 1 : 0;
        if (g_negCount == 3) {
            Serial.println("  >> Current reads NEGATIVE: swap the two thick wires on IP+ and IP-.");
        }
        if (g_flatCount == 3) {
            Serial.println("  >> No current seen: is the pump running? Is its wire going through IP+ / IP-?");
        }
    }
}
