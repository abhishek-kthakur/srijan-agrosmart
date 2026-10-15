#pragma once

#include <stddef.h>
#include <stdint.h>

// ═══════════════════════════════════════════════════════════════════════════
// srijan_aes_gcm - portable, dependency-free AES-128-GCM (NIST SP 800-38D).
//
// Purpose: the reference crypto for the PC unit tests, so every SRIJAN rule can be
// tested without an ESP32. It is validated against the NIST GCM test cases and
// against randomised vectors from Python's `cryptography` package
// (tests/srijan/).
//
// Production firmware uses the ESP32 hardware AES through mbedtls instead
// (srijan_esp32.cpp). This file is compiled only when SRIJAN_WITH_SOFT_AES is 1,
// so it never ends up in a firmware image by accident.
//
// Not constant-time against cache-timing side channels (table-based S-box); that
// is acceptable for a test reference, which is why it is not used on the device.
// ═══════════════════════════════════════════════════════════════════════════

#ifndef SRIJAN_WITH_SOFT_AES
#define SRIJAN_WITH_SOFT_AES 0
#endif

#if SRIJAN_WITH_SOFT_AES

// Encrypt `len` bytes with a 128-bit key and 96-bit nonce; the 16-byte tag covers
// `aad` and the ciphertext. `in` and `out` may be the same buffer. Returns 0.
int srijan_soft_gcm_encrypt(const uint8_t key[16], const uint8_t nonce[12],
                            const uint8_t *aad, size_t aad_len,
                            const uint8_t *in, size_t len,
                            uint8_t *out, uint8_t tag[16]);

// Verify the tag, then decrypt. Returns 0 on success; non-zero if the tag does not
// match, in which case `out` is zeroed (no unauthenticated plaintext is released).
int srijan_soft_gcm_decrypt(const uint8_t key[16], const uint8_t nonce[12],
                            const uint8_t *aad, size_t aad_len,
                            const uint8_t *in, size_t len,
                            const uint8_t tag[16], uint8_t *out);

#endif // SRIJAN_WITH_SOFT_AES
