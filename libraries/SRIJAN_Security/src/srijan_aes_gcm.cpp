#include "srijan_aes_gcm.h"

#if SRIJAN_WITH_SOFT_AES

#include <string.h>

// ── AES-128 block encryption (FIPS 197) ─────────────────────────────────────

static uint8_t g_sbox[256];
static bool    g_sbox_ready = false;

static uint8_t rotl8(uint8_t x, int s)
{
    return (uint8_t)((x << s) | (x >> (8 - s)));
}

// Generate the S-box from its mathematical definition (multiplicative inverse in
// GF(2^8) followed by the affine transform) instead of typing a 256-entry table.
static void build_sbox()
{
    if (g_sbox_ready) return;
    uint8_t p = 1, q = 1;
    do {
        p = (uint8_t)(p ^ (p << 1) ^ ((p & 0x80) ? 0x1B : 0));        // p *= 3
        q ^= (uint8_t)(q << 1);                                        // q /= 3
        q ^= (uint8_t)(q << 2);
        q ^= (uint8_t)(q << 4);
        if (q & 0x80) q ^= 0x09;
        uint8_t x = (uint8_t)(q ^ rotl8(q, 1) ^ rotl8(q, 2) ^ rotl8(q, 3) ^ rotl8(q, 4));
        g_sbox[p] = (uint8_t)(x ^ 0x63);
    } while (p != 1);
    g_sbox[0] = 0x63;
    g_sbox_ready = true;
}

static uint8_t xtime(uint8_t x)
{
    return (uint8_t)((x << 1) ^ ((x & 0x80) ? 0x1B : 0));
}

struct Aes128 {
    uint8_t rk[176];                       // 11 round keys
};

static void aes_key_expand(Aes128 *a, const uint8_t key[16])
{
    build_sbox();
    memcpy(a->rk, key, 16);
    uint8_t rcon = 1;
    for (int i = 16; i < 176; i += 4) {
        uint8_t t[4];
        memcpy(t, &a->rk[i - 4], 4);
        if (i % 16 == 0) {
            uint8_t k = t[0];
            t[0] = (uint8_t)(g_sbox[t[1]] ^ rcon);
            t[1] = g_sbox[t[2]];
            t[2] = g_sbox[t[3]];
            t[3] = g_sbox[k];
            rcon = xtime(rcon);
        }
        for (int j = 0; j < 4; j++) a->rk[i + j] = (uint8_t)(a->rk[i - 16 + j] ^ t[j]);
    }
}

static void aes_encrypt_block(const Aes128 *a, const uint8_t in[16], uint8_t out[16])
{
    uint8_t s[16];
    for (int i = 0; i < 16; i++) s[i] = (uint8_t)(in[i] ^ a->rk[i]);

    for (int round = 1; round <= 10; round++) {
        uint8_t t[16];
        // SubBytes + ShiftRows
        for (int c = 0; c < 4; c++)
            for (int r = 0; r < 4; r++)
                t[c * 4 + r] = g_sbox[s[((c + r) % 4) * 4 + r]];
        // MixColumns (skipped in the last round)
        if (round != 10) {
            for (int c = 0; c < 4; c++) {
                uint8_t *col = &t[c * 4];
                uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
                col[0] = (uint8_t)(xtime(a0) ^ (xtime(a1) ^ a1) ^ a2 ^ a3);
                col[1] = (uint8_t)(a0 ^ xtime(a1) ^ (xtime(a2) ^ a2) ^ a3);
                col[2] = (uint8_t)(a0 ^ a1 ^ xtime(a2) ^ (xtime(a3) ^ a3));
                col[3] = (uint8_t)((xtime(a0) ^ a0) ^ a1 ^ a2 ^ xtime(a3));
            }
        }
        for (int i = 0; i < 16; i++) s[i] = (uint8_t)(t[i] ^ a->rk[round * 16 + i]);
    }
    memcpy(out, s, 16);
}

// ── GHASH (multiplication in GF(2^128), SP 800-38D section 6.3) ─────────────

static void gf_mult(const uint8_t x[16], const uint8_t y[16], uint8_t z[16])
{
    uint8_t v[16];
    uint8_t acc[16] = {0};
    memcpy(v, y, 16);
    for (int i = 0; i < 128; i++) {
        if (x[i / 8] & (0x80 >> (i % 8))) {
            for (int j = 0; j < 16; j++) acc[j] ^= v[j];
        }
        bool lsb = (v[15] & 1) != 0;
        for (int j = 15; j > 0; j--) v[j] = (uint8_t)((v[j] >> 1) | (v[j - 1] << 7));
        v[0] >>= 1;
        if (lsb) v[0] ^= 0xE1;
    }
    memcpy(z, acc, 16);
}

static void ghash_update(uint8_t y[16], const uint8_t h[16], const uint8_t *data, size_t len)
{
    while (len > 0) {
        uint8_t block[16] = {0};
        size_t n = len < 16 ? len : 16;
        memcpy(block, data, n);
        for (int i = 0; i < 16; i++) y[i] ^= block[i];
        gf_mult(y, h, y);
        data += n;
        len -= n;
    }
}

static void put_be64(uint8_t *p, uint64_t v)
{
    for (int i = 7; i >= 0; i--) { p[i] = (uint8_t)v; v >>= 8; }
}

static void inc32(uint8_t ctr[16])
{
    for (int i = 15; i >= 12; i--) {
        if (++ctr[i] != 0) break;
    }
}

static void gcm_core(const Aes128 *aes, const uint8_t nonce[12],
                     const uint8_t *aad, size_t aad_len,
                     const uint8_t *text, size_t len, uint8_t *out,
                     bool encrypting, uint8_t tag[16])
{
    uint8_t h[16] = {0};
    aes_encrypt_block(aes, h, h);                         // H = E(K, 0^128)

    uint8_t j0[16];
    memcpy(j0, nonce, 12);
    j0[12] = 0; j0[13] = 0; j0[14] = 0; j0[15] = 1;       // J0 = IV || 0^31 || 1

    uint8_t y[16] = {0};
    ghash_update(y, h, aad, aad_len);
    if (!encrypting) ghash_update(y, h, text, len);       // text is ciphertext

    // CTR mode with inc32 starting from J0+1
    uint8_t ctr[16], ks[16];
    memcpy(ctr, j0, 16);
    for (size_t off = 0; off < len; off += 16) {
        inc32(ctr);
        aes_encrypt_block(aes, ctr, ks);
        size_t n = (len - off) < 16 ? (len - off) : 16;
        for (size_t i = 0; i < n; i++) out[off + i] = (uint8_t)(text[off + i] ^ ks[i]);
    }
    if (encrypting) ghash_update(y, h, out, len);         // out is ciphertext

    uint8_t lens[16];
    put_be64(lens, (uint64_t)aad_len * 8);
    put_be64(lens + 8, (uint64_t)len * 8);
    for (int i = 0; i < 16; i++) y[i] ^= lens[i];
    gf_mult(y, h, y);

    aes_encrypt_block(aes, j0, ks);
    for (int i = 0; i < 16; i++) tag[i] = (uint8_t)(y[i] ^ ks[i]);
}

int srijan_soft_gcm_encrypt(const uint8_t key[16], const uint8_t nonce[12],
                            const uint8_t *aad, size_t aad_len,
                            const uint8_t *in, size_t len,
                            uint8_t *out, uint8_t tag[16])
{
    Aes128 aes;
    aes_key_expand(&aes, key);
    gcm_core(&aes, nonce, aad, aad_len, in, len, out, true, tag);
    return 0;
}

int srijan_soft_gcm_decrypt(const uint8_t key[16], const uint8_t nonce[12],
                            const uint8_t *aad, size_t aad_len,
                            const uint8_t *in, size_t len,
                            const uint8_t tag[16], uint8_t *out)
{
    Aes128 aes;
    aes_key_expand(&aes, key);
    uint8_t expected[16];
    gcm_core(&aes, nonce, aad, aad_len, in, len, out, false, expected);

    uint8_t diff = 0;                                      // constant-time compare
    for (int i = 0; i < 16; i++) diff |= (uint8_t)(expected[i] ^ tag[i]);
    if (diff != 0) {
        memset(out, 0, len);
        return -1;
    }
    return 0;
}

#endif // SRIJAN_WITH_SOFT_AES
