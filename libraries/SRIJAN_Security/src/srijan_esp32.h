#pragma once

#include "srijan.h"

// ═══════════════════════════════════════════════════════════════════════════
// srijan_esp32 - ESP32 adapters for the SRIJAN core:
//   * AES-128-GCM through the hardware-accelerated mbedtls
//   * persistent counters in NVS (namespace "srijan")
//   * a power-on self-test of the cipher against a NIST vector
// Compiled only on the ESP32; the PC tests never see this file.
// ═══════════════════════════════════════════════════════════════════════════

#if defined(ARDUINO_ARCH_ESP32) || defined(ESP_PLATFORM)

extern const SrijanCrypto SRIJAN_CRYPTO_ESP32;
extern const SrijanStore  SRIJAN_STORE_NVS;

// Checks the cipher against NIST SP 800-38D test cases (one without and one with
// additional data) and that a corrupted tag is rejected. Run before trusting it.
bool srijan_esp32_selftest(void);

// Everything a node needs at boot: self-test, then srijan_init (boot counter in NVS),
// then the keys. Pass NULL for a link the node does not use (Node A has only A-B,
// Node C only B-C; Node B has both). Returns false if the engine is not usable, in which
// case the node must not transmit.
bool srijan_esp32_begin(SrijanContext *ctx, uint8_t node_id,
                        const uint8_t *key_a_b, const uint8_t *key_b_c);

#endif
