#ifndef PINS_H
#define PINS_H

// ═══════════════════════════════════════════════════════════════════════════
// ESP32-WROOM-32 pin map for Node B  (full netlist: Notes/HARDWARE_WIRING.md)
//
// Chosen for reliability, not convenience:
//   * LoRa sits on the native VSPI pins (18/19/23/5) - fastest, no pin-matrix routing.
//   * No signal needs GPIO 0, 2, 12 or 15 (boot-strapping pins) to be held at a level
//     at power-up, and GPIO 6-11 (flash) and 1/3 (USB serial) are untouched.
//   * Input-only pins (34-39) carry only inputs.
//   * The two I2C buses are separate: an outdoor cable fault on I2C-1 can not freeze the
//     RTC and pressure sensor on I2C-0.
// ═══════════════════════════════════════════════════════════════════════════

// ── VSPI - LoRa SX1278 (native pins) ────────────────────────────────────────
#define LORA_SCK_PIN 18
#define LORA_MISO_PIN 19
#define LORA_MOSI_PIN 23
#define LORA_CS_PIN 5       // NSS
#define LORA_RST_PIN 4
#define LORA_IRQ_PIN 35     // DIO0. Input-only pin: DIO0 is one-way and this is not a strapping pin

// ── HSPI - SD card (GPIO matrix) ────────────────────────────────────────────
#define SD_SCK_PIN 14
#define SD_MISO_PIN 26      // NOT 12: GPIO 12 selects the flash voltage at boot
#define SD_MOSI_PIN 13
#define SD_CS_PIN 27

// ── I2C-0 (Wire): BMP280 0x76, DS3231 RTC 0x68 (+EEPROM 0x57) ───────────────
#define I2C0_SDA_PIN 21
#define I2C0_SCL_PIN 22

// ── I2C-1 (Wire1): PCA9685 LED driver 0x40, SEN0575 rain gauge 0x1D ─────────
// The gauge's cable is outdoors; keeping it off I2C-0 protects the RTC and BMP280.
#define I2C1_SDA_PIN 33
#define I2C1_SCL_PIN 32
#define RAIN_I2C_ADDR 0x1D  // SEN0575 in I2C mode (mode switch on the board must be set to I2C)

// ── Pi Pico HMI co-processor link - UART2 (Serial2) ─────────────────────────
// ESP32 GPIO17 (TX2) → Pi Pico GP1 (RX)
// ESP32 GPIO16 (RX2) ← Pi Pico GP0 (TX)
#define PILINK_TX_PIN  17   // ESP32 TX2 → Pi Pico RX
#define PILINK_RX_PIN  16   // ESP32 RX2 ← Pi Pico TX
#define PILINK_BAUD    115200

// Spare, safe for future use: GPIO 25, 36, 39 (input-only), 15 (strapping: avoid for
// anything that is high at reset).

// ── PCA9685 16-channel PWM LED driver (I2C-1 Wire1: SDA=33 SCL=32) ──────────
// I2C address: 0x40 (all address pins grounded — factory default)
// PWM frequency: 1000 Hz (no visible flicker; fast enough for all LED types)
// 12-bit resolution: 0 = full off, 4095 = full on
#define LED_PCA9685_ADDR 0x40

#define LED_CH_SYSTEM_OK 0  // Green  — all buses OK, no faults, all tasks alive
#define LED_CH_FAULT 1      // Red    — global_health_flag != 0 (any active fault)
#define LED_CH_LORA 2       // Blue   — Node A or Node C seen within timeout window
#define LED_CH_WIFI 3       // Cyan   — WiFi station connected to AP
#define LED_CH_NODE_A 4     // White  — Node A packet received within 10 min
#define LED_CH_NODE_C 5     // Yellow — Node C heartbeat received within 5 min
#define LED_CH_IRRIGATION 6 // Teal   — irrigation command pending (pump running)
#define LED_CH_WARNING 7    // Amber  — battery low, heap warn, or storage warn

// PWM brightness levels
#define LED_PWM_FULL 4095 // 100% — solid on
#define LED_PWM_DIM 512   // 12%  — standby glow
#define LED_PWM_OFF 0     // 0%   — off

#endif