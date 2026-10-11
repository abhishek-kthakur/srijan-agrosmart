#pragma once

// ═══════════════════════════════════════════════════════════════════════════
// PIN DEFINITIONS (AgroSmart Node A)
// ═══════════════════════════════════════════════════════════════════════════

// LoRa SPI
#define LORA_SCK_PIN    18
#define LORA_MISO_PIN   19
#define LORA_MOSI_PIN   23
#define LORA_SS_PIN      5
#define LORA_RST_PIN    14
#define LORA_DIO0_PIN    2

// RS-485 Modbus
#define RE_DE_PIN        4
#define RX2_PIN         16
#define TX2_PIN         17

// GPS (NEO-6M / NEO-M8N) on UART1 — wire module TX -> GPS_RX_PIN.
// GPS_TX_PIN is only for sending config to the module; it must be a real
// free pin because passing -1 makes UART1 fall back to GPIO10 (flash pin).
// CHANGE THESE to match your actual wiring.
#define GPS_RX_PIN      32
#define GPS_TX_PIN      13

// Discrete LEDs (direct GPIO, no driver)
#define PIN_LED_WHITE   25
#define PIN_LED_GREEN   26
#define PIN_LED_YELLOW  27
#define PIN_LED_RED     33
