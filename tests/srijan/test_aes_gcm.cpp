// Host test: portable AES-128-GCM against NIST cases and OpenSSL-generated vectors.
#include <stdint.h>
#include <string.h>
#include <vector>
#include <string>
#include "mini_test.h"
#include "srijan_aes_gcm.h"

struct Vec {
    const char *key, *nonce, *aad, *pt, *ct, *tag;
};

static const Vec VECS[] = {
#include "gcm_vectors.inc"
};

static std::vector<uint8_t> unhex(const char *s)
{
    std::vector<uint8_t> out;
    size_t n = strlen(s);
    for (size_t i = 0; i + 1 < n; i += 2) {
        unsigned v = 0;
        sscanf(s + i, "%2x", &v);
        out.push_back((uint8_t)v);
    }
    return out;
}

TEST(matches_nist_and_openssl_vectors_when_encrypting)
{
    int n = (int)(sizeof(VECS) / sizeof(VECS[0]));
    CHECK(n >= 100);
    for (int i = 0; i < n; i++) {
        auto key = unhex(VECS[i].key), nonce = unhex(VECS[i].nonce), aad = unhex(VECS[i].aad);
        auto pt = unhex(VECS[i].pt), ct = unhex(VECS[i].ct), tag = unhex(VECS[i].tag);
        std::vector<uint8_t> out(pt.size() + 1);
        uint8_t got_tag[16];
        srijan_soft_gcm_encrypt(key.data(), nonce.data(), aad.data(), aad.size(),
                                pt.data(), pt.size(), out.data(), got_tag);
        CHECK(memcmp(out.data(), ct.data(), ct.size()) == 0);
        CHECK(memcmp(got_tag, tag.data(), 16) == 0);
    }
}

TEST(decrypts_every_vector_back_to_the_plaintext)
{
    int n = (int)(sizeof(VECS) / sizeof(VECS[0]));
    for (int i = 0; i < n; i++) {
        auto key = unhex(VECS[i].key), nonce = unhex(VECS[i].nonce), aad = unhex(VECS[i].aad);
        auto pt = unhex(VECS[i].pt), ct = unhex(VECS[i].ct), tag = unhex(VECS[i].tag);
        std::vector<uint8_t> out(ct.size() + 1);
        int r = srijan_soft_gcm_decrypt(key.data(), nonce.data(), aad.data(), aad.size(),
                                        ct.data(), ct.size(), tag.data(), out.data());
        CHECK_EQ(r, 0);
        CHECK(memcmp(out.data(), pt.data(), pt.size()) == 0);
    }
}

TEST(any_single_bit_flip_is_detected_and_releases_no_plaintext)
{
    // A 91-byte payload with a 16-byte AAD, like a real SRIJAN sensor frame.
    uint8_t key[16], nonce[12], aad[16], pt[91], ct[91], tag[16], out[91];
    for (int i = 0; i < 16; i++) { key[i] = (uint8_t)(i * 7 + 1); aad[i] = (uint8_t)(0xA0 + i); }
    for (int i = 0; i < 12; i++) nonce[i] = (uint8_t)(0x30 + i);
    for (int i = 0; i < 91; i++) pt[i] = (uint8_t)(i * 3);
    srijan_soft_gcm_encrypt(key, nonce, aad, sizeof aad, pt, sizeof pt, ct, tag);

    CHECK_EQ(srijan_soft_gcm_decrypt(key, nonce, aad, sizeof aad, ct, sizeof ct, tag, out), 0);

    for (int bit = 0; bit < 91 * 8; bit++) {                   // every ciphertext bit
        uint8_t bad[91];
        memcpy(bad, ct, sizeof ct);
        bad[bit / 8] ^= (uint8_t)(1 << (bit % 8));
        memset(out, 0x55, sizeof out);
        CHECK(srijan_soft_gcm_decrypt(key, nonce, aad, sizeof aad, bad, sizeof bad, tag, out) != 0);
        for (size_t i = 0; i < sizeof out; i++) CHECK_EQ(out[i], 0);   // nothing leaks
    }
    for (int bit = 0; bit < 16 * 8; bit++) {                   // every tag bit
        uint8_t bad[16];
        memcpy(bad, tag, 16);
        bad[bit / 8] ^= (uint8_t)(1 << (bit % 8));
        CHECK(srijan_soft_gcm_decrypt(key, nonce, aad, sizeof aad, ct, sizeof ct, bad, out) != 0);
    }
    for (int bit = 0; bit < 16 * 8; bit++) {                   // every AAD (header) bit
        uint8_t bad[16];
        memcpy(bad, aad, 16);
        bad[bit / 8] ^= (uint8_t)(1 << (bit % 8));
        CHECK(srijan_soft_gcm_decrypt(key, nonce, bad, sizeof bad, ct, sizeof ct, tag, out) != 0);
    }
    for (int bit = 0; bit < 12 * 8; bit++) {                   // every nonce bit
        uint8_t bad[12];
        memcpy(bad, nonce, 12);
        bad[bit / 8] ^= (uint8_t)(1 << (bit % 8));
        CHECK(srijan_soft_gcm_decrypt(key, bad, aad, sizeof aad, ct, sizeof ct, tag, out) != 0);
    }
    for (int bit = 0; bit < 16 * 8; bit++) {                   // every key bit
        uint8_t bad[16];
        memcpy(bad, key, 16);
        bad[bit / 8] ^= (uint8_t)(1 << (bit % 8));
        CHECK(srijan_soft_gcm_decrypt(bad, nonce, aad, sizeof aad, ct, sizeof ct, tag, out) != 0);
    }
}

TEST(in_place_encrypt_and_decrypt_work)
{
    uint8_t key[16] = {1, 2, 3}, nonce[12] = {9}, aad[4] = {7, 7, 7, 7}, tag[16];
    uint8_t buf[50], orig[50];
    for (int i = 0; i < 50; i++) buf[i] = orig[i] = (uint8_t)(i + 11);
    srijan_soft_gcm_encrypt(key, nonce, aad, sizeof aad, buf, sizeof buf, buf, tag);
    CHECK(memcmp(buf, orig, sizeof buf) != 0);
    CHECK_EQ(srijan_soft_gcm_decrypt(key, nonce, aad, sizeof aad, buf, sizeof buf, tag, buf), 0);
    CHECK(memcmp(buf, orig, sizeof buf) == 0);
}

int main()
{
    RUN(matches_nist_and_openssl_vectors_when_encrypting);
    RUN(decrypts_every_vector_back_to_the_plaintext);
    RUN(any_single_bit_flip_is_detected_and_releases_no_plaintext);
    RUN(in_place_encrypt_and_decrypt_work);
    return TEST_SUMMARY();
}
