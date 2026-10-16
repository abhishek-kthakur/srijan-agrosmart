#include "srijan_esp32.h"

#if defined(ARDUINO_ARCH_ESP32) || defined(ESP_PLATFORM)

#include <Arduino.h>
#include <Preferences.h>
#include <string.h>
#include "mbedtls/gcm.h"
#include "esp_random.h"

// ── AES-128-GCM via mbedtls (hardware accelerated on the ESP32) ─────────────

static int esp32_encrypt(const uint8_t key[16], const uint8_t nonce[12],
                         const uint8_t *aad, size_t aad_len,
                         const uint8_t *in, size_t len, uint8_t *out, uint8_t tag[16])
{
    mbedtls_gcm_context gcm;
    mbedtls_gcm_init(&gcm);
    int r = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, 128);
    if (r == 0) {
        r = mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_ENCRYPT, len, nonce, 12,
                                      aad, aad_len, in, out, 16, tag);
    }
    mbedtls_gcm_free(&gcm);
    return r;
}

static int esp32_decrypt(const uint8_t key[16], const uint8_t nonce[12],
                         const uint8_t *aad, size_t aad_len,
                         const uint8_t *in, size_t len, const uint8_t tag[16], uint8_t *out)
{
    mbedtls_gcm_context gcm;
    mbedtls_gcm_init(&gcm);
    int r = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, 128);
    if (r == 0) {
        // mbedtls compares the tag in constant time and zeroes `out` on failure.
        r = mbedtls_gcm_auth_decrypt(&gcm, len, nonce, 12, aad, aad_len, tag, 16, in, out);
    }
    mbedtls_gcm_free(&gcm);
    return r;
}

const SrijanCrypto SRIJAN_CRYPTO_ESP32 = {esp32_encrypt, esp32_decrypt};

// ── NVS store ────────────────────────────────────────────────────────────────

static SrijanStoreResult nvs_load(void *, const char *key, uint64_t *value)
{
    Preferences p;
    if (!p.begin("srijan", false)) return SRIJAN_STORE_ERROR;
    if (!p.isKey(key)) {
        p.end();
        return SRIJAN_STORE_NOT_FOUND;
    }
    *value = p.getULong64(key, 0);
    p.end();
    return SRIJAN_STORE_OK;
}

static bool nvs_save(void *, const char *key, uint64_t value)
{
    Preferences p;
    if (!p.begin("srijan", false)) return false;
    size_t written = p.putULong64(key, value);      // nvs_set + nvs_commit: durable on return
    p.end();
    return written == sizeof(uint64_t);
}

const SrijanStore SRIJAN_STORE_NVS = {nvs_load, nvs_save, NULL};

// ── self-test ────────────────────────────────────────────────────────────────

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static size_t unhex(const char *s, uint8_t *out, size_t cap)
{
    size_t n = 0;
    while (s[0] && s[1] && n < cap) {
        out[n++] = (uint8_t)((hexval(s[0]) << 4) | hexval(s[1]));
        s += 2;
    }
    return n;
}

struct SelfTestCase {
    const char *key, *nonce, *aad, *pt, *ct, *tag;
};

// NIST GCM specification test cases 2 and 4 (AES-128).
static const SelfTestCase SELFTEST[] = {
    {"00000000000000000000000000000000", "000000000000000000000000", "",
     "00000000000000000000000000000000",
     "0388dace60b6a392f328c2b971b2fe78", "ab6e47d42cec13bdf53a67b21257bddf"},
    {"feffe9928665731c6d6a8f9467308308", "cafebabefacedbaddecaf888",
     "feedfacedeadbeeffeedfacedeadbeefabaddad2",
     "d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a72"
     "1c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39",
     "42831ec2217774244b7221b784d0d49ce3aa212f2c02a4e035c17e2329aca12e"
     "21d514b25466931c7d8f6a5aac84aa051ba30b396a0aac973d58e091",
     "5bc94fbc3221a5db94fae95ae7121a47"},
};

bool srijan_esp32_selftest(void)
{
    for (size_t i = 0; i < sizeof(SELFTEST) / sizeof(SELFTEST[0]); i++) {
        uint8_t key[16], nonce[12], aad[32], pt[64], ct[64], tag[16], out[64], back[64], got_tag[16];
        unhex(SELFTEST[i].key, key, sizeof key);
        unhex(SELFTEST[i].nonce, nonce, sizeof nonce);
        size_t aad_len = unhex(SELFTEST[i].aad, aad, sizeof aad);
        size_t len = unhex(SELFTEST[i].pt, pt, sizeof pt);
        unhex(SELFTEST[i].ct, ct, sizeof ct);
        unhex(SELFTEST[i].tag, tag, sizeof tag);

        if (esp32_encrypt(key, nonce, aad, aad_len, pt, len, out, got_tag) != 0) return false;
        if (memcmp(out, ct, len) != 0 || memcmp(got_tag, tag, 16) != 0) return false;
        if (esp32_decrypt(key, nonce, aad, aad_len, ct, len, tag, back) != 0) return false;
        if (memcmp(back, pt, len) != 0) return false;

        uint8_t bad_tag[16];
        memcpy(bad_tag, tag, 16);
        bad_tag[0] ^= 1;
        if (esp32_decrypt(key, nonce, aad, aad_len, ct, len, bad_tag, back) == 0) return false;
    }
    return true;
}

bool srijan_esp32_begin(SrijanContext *ctx, uint8_t node_id,
                        const uint8_t *key_a_b, const uint8_t *key_b_c)
{
    if (!srijan_esp32_selftest()) {
        Serial.println("[SRIJAN] FATAL: AES-GCM self-test FAILED - security disabled, node will not transmit");
        memset(ctx, 0, sizeof(*ctx));
        ctx->state = SRIJAN_STATE_FAULT;
        return false;
    }
    if (!srijan_init(ctx, node_id, &SRIJAN_CRYPTO_ESP32, &SRIJAN_STORE_NVS, esp_random())) {
        Serial.println("[SRIJAN] FATAL: boot counter could not be read from NVS - node will not transmit");
        return false;
    }
    // A supplied key that is rejected (all zero = srijan_keys.h still has its placeholder)
    // means this node was never provisioned: stay silent rather than run unprotected.
    if (key_a_b && !srijan_set_key(ctx, SRIJAN_LINK_A_B, key_a_b)) {
        Serial.println("[SRIJAN] FATAL: A-B key is the all-zero placeholder - run tools/gen_srijan_keys.py");
        ctx->state = SRIJAN_STATE_FAULT;
        return false;
    }
    if (key_b_c && !srijan_set_key(ctx, SRIJAN_LINK_B_C, key_b_c)) {
        Serial.println("[SRIJAN] FATAL: B-C key is the all-zero placeholder - run tools/gen_srijan_keys.py");
        ctx->state = SRIJAN_STATE_FAULT;
        return false;
    }
    Serial.printf("[SRIJAN] Ready: node 0x%02X, boot #%lu, self-test passed\n",
                  node_id, (unsigned long)ctx->boot_id);
    return true;
}

#endif
