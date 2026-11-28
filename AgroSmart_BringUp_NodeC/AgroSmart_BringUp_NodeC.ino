// ============================================================
// AgroSmart_BringUp_NodeC.ino — Node C stage-by-stage hardware check
//
// For building Node C one part at a time, before the real firmware:
//   - relays: switch the pump and the valve by hand from the Serial Monitor,
//     each switch-on ends by itself after TEST_ON_MAX_MS
//   - sensors: ACS712 on GPIO35, flow sensor on GPIO34, INA219 battery voltage over I2C
//   - pump current: the ACS712 zero level is measured at start-up (pump off); while the pump
//     runs, the report shows the current in amps and points out wrong wiring
//     (IP+/IP- swapped, or the pump wire not passing through the sensor)
//
// Needs the "Adafruit INA219" library (the Node C firmware uses it too).
// Pins are the same as AgroSmart_NodeC/pins.h. Serial Monitor at 115200 baud,
// line ending "Newline" or "No line ending". Type a letter and press Enter:
//   p  pump ON       v  valve ON       b  both (valve first, pump 1.5 s later)
//   x  everything OFF (any other key does the same)
//   m  sensor report every second, on/off      i  I2C scan + battery
//   z  measure the ACS712 zero level again (pump must be off)                h  help
// ============================================================

#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_INA219.h>  // same library as AgroSmart_NodeC/sensors.cpp ("Adafruit INA219")

static const int PUMP_RELAY_PIN   = 25;  // relay IN1, active-LOW: LOW = on, HIGH = off
static const int VALVE_ZONE_1_PIN = 26;  // relay IN2, active-LOW
static const int FLOW_PULSE_PIN   = 34;
static const int ACS712_PIN       = 35;
static const int I2C_SDA_PIN      = 21;
static const int I2C_SCL_PIN      = 22;
static const uint8_t INA219_ADDR  = 0x40;

static const float DIVIDER_SCALE      = 0.544138f;  // same as AgroSmart_NodeC/config.h (9.76k over 11.65k)
static const uint32_t TEST_ON_MAX_MS  = 60000;      // every manual switch-on ends by itself after this
                                                    // (60 s: long enough to fill a bucket for the flow check)
static const uint32_t VALVE_LEAD_MS   = 1500;       // 'b': valve opens this long before the pump starts
static const float ACS712_MV_PER_A    = 66.0f;      // 30 A module, same as AgroSmart_NodeC/config.h
static const int ZERO_CAL_SAMPLES     = 64;         // same as AgroSmart_NodeC/config.h

static volatile uint32_t g_pulses = 0;
static bool g_pumpOn = false, g_valveOn = false, g_pumpPending = false;
static uint32_t g_onSinceMs = 0;
static bool g_report = false;
static float g_zeroSensorMv = 0.0f;  // ACS712 OUT at zero current, in the sensor's scale (about 2500 mV)
static uint8_t g_negCount = 0, g_flatCount = 0;

// Battery limits, same as AgroSmart_NodeC/config.h.
static const float BATTERY_LOW_V   = 11.2f;  // Node C reports low battery below this
static const float PLAUSIBLE_MIN_V = 8.0f;   // outside 8-16 V the firmware distrusts the reading
static const float PLAUSIBLE_MAX_V = 16.0f;

static Adafruit_INA219 g_ina219(INA219_ADDR);
static bool g_inaOk = false;

static void IRAM_ATTR onFlowPulse()
{
    g_pulses = g_pulses + 1;  // single writer (this ISR); avoids the deprecated volatile ++
}

static void setPump(bool on)
{
    digitalWrite(PUMP_RELAY_PIN, on ? LOW : HIGH);
    g_pumpOn    = on;
    g_negCount  = 0;
    g_flatCount = 0;
    Serial.println(on ? "[PUMP]  ON  (relay 1 should click, relay LED on)" : "[PUMP]  OFF");
}

static void setValve(bool on)
{
    digitalWrite(VALVE_ZONE_1_PIN, on ? LOW : HIGH);
    g_valveOn = on;
    Serial.println(on ? "[VALVE] ON  (relay 2 should click, relay LED on)" : "[VALVE] OFF");
}

static void allOff()
{
    g_pumpPending = false;
    if (g_pumpOn) setPump(false);
    if (g_valveOn) setValve(false);
    // Assert both again even if they already were off: costs nothing, covers a glitch.
    digitalWrite(PUMP_RELAY_PIN, HIGH);
    digitalWrite(VALVE_ZONE_1_PIN, HIGH);
}

static uint32_t averageMilliVolts(int pin)
{
    uint32_t sum = 0;
    for (int i = 0; i < 32; i++) sum += analogReadMilliVolts(pin);
    return sum / 32;
}

static void scanI2c()
{
    Serial.println("I2C scan (SDA=21, SCL=22):");
    int found = 0;
    bool ina  = false;
    for (uint8_t addr = 1; addr < 127; addr++) {
        Wire.beginTransmission(addr);
        if (Wire.endTransmission() == 0) {
            Serial.printf("  found 0x%02X%s\n", addr, addr == INA219_ADDR ? "  <- INA219 battery sensor" : "");
            found++;
            if (addr == INA219_ADDR) ina = true;
        }
    }
    if (found == 0) {
        Serial.println("  nothing found -> INA219: check VCC=3V3, GND, SDA->21, SCL->22 (try swapping 21/22)");
    } else {
        Serial.println(ina ? "  INA219 OK" : "  INA219 not at 0x40 -> check its A0/A1 address pads");
    }
    Serial.println();
}

// Battery voltage through the INA219, the same way AgroSmart_NodeC/sensors.cpp reads it
// (bus voltage: Vin- against the INA219's GND). Retries the start-up if the chip was missing.
static void printBattery()
{
    if (!g_inaOk) g_inaOk = g_ina219.begin(&Wire);
    if (!g_inaOk) {
        Serial.println("BATTERY INA219 not answering at 0x40 (type i for an I2C scan)");
        return;
    }
    const float v = g_ina219.getBusVoltage_V();
    const char *verdict;
    if (isnan(v)) {
        Serial.println("BATTERY read failed (loose SDA/SCL wire?)");
        return;
    } else if (v < 5.0f) {
        // A floating Vin- wanders between 0 and about 2 V; no 12 V battery is ever this low.
        verdict = "NO VOLTAGE: Vin+/Vin- not on battery +, or battery - not joined to ESP32 GND";
    } else if (v < PLAUSIBLE_MIN_V || v > PLAUSIBLE_MAX_V) {
        verdict = "OUT OF RANGE: the firmware would ignore this and use 12.0 V instead";
    } else if (v < BATTERY_LOW_V) {
        verdict = "LOW: Node C would report low battery and Node B would stop irrigating";
    } else {
        verdict = "OK";
    }
    Serial.printf("BATTERY %.2f V   %s\n", v, verdict);
}

// At zero current the sensor rests at 2.5 V; the pin sees that times DIVIDER_SCALE.
static const char *acsVerdict(uint32_t mv)
{
    // The sensor rests at half its own supply: 2.5 V on the 5 V buck, about 2.1-2.3 V when it
    // runs from the ESP32 VIN pin on USB, so the OK window spans both.
    const float expected = 2500.0f * DIVIDER_SCALE;
    if (mv < 300) return "NO SIGNAL: ACS712 OUT not reaching the pin 35 row, or ACS712 has no 5 V";
    if (mv >= expected - 400.0f && mv <= expected + 200.0f) return "OK at zero current (sensor at half its supply)";
    if (mv >= 2300 && mv <= 2800) return "TOO HIGH: bottom resistor (pin 35 row to GND) missing, OR 5V line far above 5 V";
    if (mv > expected) return "TOO HIGH: resistors swapped, or 5V line above 5 V";
    return "TOO LOW: check both divider resistors and the 5V line";
}

// ACS712 OUT in mV, undoing the divider (the pin sees OUT x DIVIDER_SCALE).
static float readSensorMv()
{
    return averageMilliVolts(ACS712_PIN) / DIVIDER_SCALE;
}

static void measureZero()
{
    if (g_pumpOn) {
        Serial.println("Switch the pump off (x) before measuring the zero level.");
        return;
    }
    delay(300);  // let the motor stop and the sensor settle
    float sum = 0.0f;
    for (int i = 0; i < ZERO_CAL_SAMPLES; i++) {
        sum += readSensorMv();
        delay(5);
    }
    g_zeroSensorMv        = sum / ZERO_CAL_SAMPLES;
    const uint32_t pinMv  = (uint32_t)(g_zeroSensorMv * DIVIDER_SCALE);
    Serial.printf("ACS712 zero level: sensor OUT %.0f mV (pin 35 %lu mV)  %s\n", g_zeroSensorMv,
                  (unsigned long)pinMv, acsVerdict(pinMv));
}

// Pump current against the zero level. After the 1 s start-up surge it points out wrong wiring.
static void printPumpCurrent()
{
    const float deltaMv = readSensorMv() - g_zeroSensorMv;
    Serial.printf("PUMP   current %5.2f A (%+5.0f mV from zero)\n", deltaMv / ACS712_MV_PER_A, deltaMv);
    if (millis() - g_onSinceMs < 1000) return;
    g_negCount  = (deltaMv < -40.0f) ? g_negCount + 1 : 0;
    g_flatCount = (deltaMv > -40.0f && deltaMv < 40.0f) ? g_flatCount + 1 : 0;
    if (g_negCount == 3) Serial.println("  >> Current reads NEGATIVE: swap the two thick wires on IP+ and IP-.");
    if (g_flatCount == 3) Serial.println("  >> No current seen: is the pump running? Does its wire pass through IP+/IP-?");
}

static void printHelp()
{
    Serial.println("Commands (type the letter, press Enter):");
    Serial.println("  p = pump ON      v = valve ON      b = both (valve, then pump 1.5 s later)");
    Serial.printf("  x = everything OFF (any other key too). Every ON ends by itself after %lu s.\n",
                  (unsigned long)(TEST_ON_MAX_MS / 1000));
    Serial.println("  m = sensor report every second on/off   i = I2C scan + battery");
    Serial.println("  z = ACS712 zero level again (pump off)  h = this help\n");
}

static void handleKey(char c)
{
    if (c == '\r' || c == '\n' || c == ' ') return;
    switch (c) {
        case 'p':
            if (!g_pumpOn) {
                setPump(true);
                g_onSinceMs = millis();
            }
            break;
        case 'v':
            if (!g_valveOn) {
                setValve(true);
                g_onSinceMs = millis();
            }
            break;
        case 'b':
            if (!g_valveOn) setValve(true);
            g_onSinceMs   = millis();
            g_pumpPending = !g_pumpOn;
            break;
        case 'm':
            g_report = !g_report;
            Serial.println(g_report ? "Sensor report ON" : "Sensor report OFF");
            break;
        case 'i':
            scanI2c();
            printBattery();
            break;
        case 'z': measureZero(); break;
        case 'h': printHelp(); break;
        default:
            Serial.println("[STOP]  everything OFF");
            allOff();
            break;
    }
}

void setup()
{
    // Relays off before the pins become outputs, then again after.
    digitalWrite(PUMP_RELAY_PIN, HIGH);
    digitalWrite(VALVE_ZONE_1_PIN, HIGH);
    pinMode(PUMP_RELAY_PIN, OUTPUT);
    pinMode(VALVE_ZONE_1_PIN, OUTPUT);
    digitalWrite(PUMP_RELAY_PIN, HIGH);
    digitalWrite(VALVE_ZONE_1_PIN, HIGH);

    Serial.begin(115200);
    delay(500);
    Serial.println("\n=== Node C hardware check (both relays OFF at start) ===\n");

    analogReadResolution(12);
    pinMode(ACS712_PIN, INPUT);
    pinMode(FLOW_PULSE_PIN, INPUT);
    attachInterrupt(digitalPinToInterrupt(FLOW_PULSE_PIN), onFlowPulse, FALLING);

    Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN);
    Wire.setTimeOut(50);
    scanI2c();
    printBattery();
    measureZero();
    Serial.println();

    printHelp();
}

void loop()
{
    static uint32_t lastReportMs = 0;
    static uint32_t minFlowMv = 4000, maxFlowMv = 0;

    while (Serial.available()) handleKey((char)Serial.read());

    const uint32_t now = millis();
    if (g_pumpPending && now - g_onSinceMs >= VALVE_LEAD_MS) {
        g_pumpPending = false;
        setPump(true);
    }
    if ((g_pumpOn || g_valveOn || g_pumpPending) && now - g_onSinceMs >= TEST_ON_MAX_MS) {
        Serial.printf("[STOP]  %lu s test time over\n", (unsigned long)(TEST_ON_MAX_MS / 1000));
        allOff();
    }

    uint32_t flowMv = analogReadMilliVolts(FLOW_PULSE_PIN);
    if (flowMv < minFlowMv) minFlowMv = flowMv;
    if (flowMv > maxFlowMv) maxFlowMv = flowMv;

    if (now - lastReportMs >= 1000) {
        lastReportMs = now;
        noInterrupts();
        uint32_t pulses = g_pulses;
        g_pulses        = 0;
        interrupts();

        if (g_report) {
            uint32_t acsMv = averageMilliVolts(ACS712_PIN);
            Serial.printf("ACS712 pin35=%4lu mV (sensor OUT about %.2f V) %s\n", (unsigned long)acsMv,
                          acsMv / 1000.0f / DIVIDER_SCALE, g_pumpOn ? "(pump ON: higher than zero is expected)"
                                                                    : acsVerdict(acsMv));
            if (g_pumpOn) printPumpCurrent();
            Serial.printf("FLOW   pin34 %4lu..%4lu mV, %lu pulses in the last second\n", (unsigned long)minFlowMv,
                          (unsigned long)maxFlowMv, (unsigned long)pulses);
            printBattery();
            Serial.println();
        }
        minFlowMv = 4000;
        maxFlowMv = 0;
    }
    delay(2);
}
