/**
 * @file    srijan_security.cpp
 * @brief   SRIJAN Security Engine — AES-128-GCM Implementation
 *
 * Uses ESP32's hardware-accelerated mbedtls for cryptographic operations.
 * All keys are loaded from Encrypted NVS at runtime — never hardcoded.
 *
 * Design decisions implemented here:
 *   D1: Per-Link Keys (KEY_A_B, KEY_B_C, KEY_PICO_B)
 *   D2: Encrypted NVS key storage
 *   D3: Static keys with deterministic nonces (no rotation)
 *   D4: Log-and-Drop on security violations (fail-secure)
 *   D6: Implicit identity via key selection
 */

#include "srijan_security.h"
#include <Arduino.h>
#include <string.h>
#include <Preferences.h>      // ESP32 NVS wrapper

// ESP32 Hardware Cryptography
#include "mbedtls/gcm.h"
#include "esp_system.h"        // esp_random() — hardware TRNG

// ═══════════════════════════════════════════════════════════════════
// NVS Configuration
// ═══════════════════════════════════════════════════════════════════

static const char* NVS_NAMESPACE = "srijan";

// NVS key names for each per-link key
static const char* NVS_KEY_NAMES[SRIJAN_KEY_COUNT] = {
    "key_a_b",      // SRIJAN_KEY_A_B
    "key_b_c",      // SRIJAN_KEY_B_C
    "key_pico_b"    // SRIJAN_KEY_PICO_B
};

// ═══════════════════════════════════════════════════════════════════
// Internal: Nonce Construction
// ═══════════════════════════════════════════════════════════════════

/**
 * Deterministically construct the 12-byte GCM nonce from the header.
 * Both sender and receiver independently construct the same nonce
 * without ever transmitting it.
 *
 * Layout:
 *   [0]    sender_id
 *   [1]    receiver_id
 *   [2-5]  sequence_id (little-endian)
 *   [6-9]  timestamp_epoch (little-endian)
 *   [10-11] zero padding
 */
static void construct_nonce(const SrijanHeader* hdr, uint8_t nonce[SRIJAN_GCM_NONCE_LEN])
{
    memset(nonce, 0, SRIJAN_GCM_NONCE_LEN);
    nonce[0] = hdr->sender_id;
    nonce[1] = hdr->receiver_id;
    memcpy(&nonce[2], &hdr->sequence_id, 4);
    memcpy(&nonce[6], &hdr->timestamp_epoch, 4);
}

// ═══════════════════════════════════════════════════════════════════
// Internal: Per-Link Key Resolution (Decision D1 + D6)
// ═══════════════════════════════════════════════════════════════════

int srijan_resolve_key(uint8_t sender_id, uint8_t receiver_id)
{
    // Node A ↔ Node B
    if ((sender_id == SRIJAN_NODE_A && receiver_id == SRIJAN_NODE_B) ||
        (sender_id == SRIJAN_NODE_B && receiver_id == SRIJAN_NODE_A)) {
        return SRIJAN_KEY_A_B;
    }

    // Node B ↔ Node C
    if ((sender_id == SRIJAN_NODE_B && receiver_id == SRIJAN_NODE_C) ||
        (sender_id == SRIJAN_NODE_C && receiver_id == SRIJAN_NODE_B)) {
        return SRIJAN_KEY_B_C;
    }

    // Pi Pico ↔ Node B
    if ((sender_id == SRIJAN_NODE_PICO && receiver_id == SRIJAN_NODE_B) ||
        (sender_id == SRIJAN_NODE_B && receiver_id == SRIJAN_NODE_PICO)) {
        return SRIJAN_KEY_PICO_B;
    }

    return -1; // Unknown link — no key exists for this pair
}

// ═══════════════════════════════════════════════════════════════════
// Internal: Get current epoch from context
// ═══════════════════════════════════════════════════════════════════

uint32_t srijan_get_epoch(const SrijanContext* ctx)
{
    if (!ctx->clock_valid) return 0;
    return ctx->epoch_offset + (uint32_t)(millis() / 1000);
}

// ═══════════════════════════════════════════════════════════════════
// Public: Initialization
// ═══════════════════════════════════════════════════════════════════

void srijan_init(SrijanContext* ctx)
{
    memset(ctx, 0, sizeof(SrijanContext));
    ctx->state = SRIJAN_STATE_BOOT;
    ctx->clock_valid = false;

    Serial.println("[SRIJAN] Security engine initialized.");
    Serial.println("[SRIJAN] State: BOOT — awaiting key load and clock sync.");
}

// ═══════════════════════════════════════════════════════════════════
// Public: Key Management (Decision D2 — Encrypted NVS)
// ═══════════════════════════════════════════════════════════════════

bool srijan_load_key_from_nvs(SrijanContext* ctx, SrijanKeyId_t key_id)
{
    if (key_id >= SRIJAN_KEY_COUNT) return false;

    Preferences prefs;
    if (!prefs.begin(NVS_NAMESPACE, true)) { // read-only
        Serial.printf("[SRIJAN] ERROR: Cannot open NVS namespace '%s'\n", NVS_NAMESPACE);
        return false;
    }

    size_t len = prefs.getBytes(NVS_KEY_NAMES[key_id], ctx->keys[key_id], SRIJAN_AES_KEY_LEN);
    prefs.end();

    if (len != SRIJAN_AES_KEY_LEN) {
        Serial.printf("[SRIJAN] ERROR: Key '%s' not found or wrong size in NVS (got %d bytes)\n",
                      NVS_KEY_NAMES[key_id], (int)len);
        ctx->key_loaded[key_id] = false;
        return false;
    }

    ctx->key_loaded[key_id] = true;
    Serial.printf("[SRIJAN] Key '%s' loaded from NVS (%d bytes)\n", NVS_KEY_NAMES[key_id], SRIJAN_AES_KEY_LEN);
    return true;
}

void srijan_set_key(SrijanContext* ctx, SrijanKeyId_t key_id, const uint8_t key_data[SRIJAN_AES_KEY_LEN])
{
    if (key_id >= SRIJAN_KEY_COUNT) return;
    memcpy(ctx->keys[key_id], key_data, SRIJAN_AES_KEY_LEN);
    ctx->key_loaded[key_id] = true;
    Serial.printf("[SRIJAN] Key '%s' set directly (%d bytes)\n", NVS_KEY_NAMES[key_id], SRIJAN_AES_KEY_LEN);
}

void srijan_set_clock(SrijanContext* ctx, uint32_t current_epoch)
{
    // epoch_offset = true_time - (millis()/1000)
    ctx->epoch_offset = current_epoch - (uint32_t)(millis() / 1000);
    ctx->clock_valid = true;
    Serial.printf("[SRIJAN] Clock set. Epoch: %lu, offset: %lu\n", current_epoch, ctx->epoch_offset);
}

// ═══════════════════════════════════════════════════════════════════
// Public: Seal (Encrypt + Authenticate)
// ═══════════════════════════════════════════════════════════════════

bool srijan_seal(SrijanContext* ctx,
                 uint8_t packet_type, uint8_t sender_id, uint8_t receiver_id,
                 const uint8_t* payload, size_t payload_len,
                 SrijanSecureFrame* out_frame)
{
    // ── Validate ─────────────────────────────────────────────────
    if (payload_len > SRIJAN_MAX_PAYLOAD_SIZE) {
        Serial.printf("[SRIJAN] SEAL ERROR: payload %d > max %d bytes\n",
                      (int)payload_len, SRIJAN_MAX_PAYLOAD_SIZE);
        return false;
    }

    // ── Resolve per-link key (Decision D1) ───────────────────────
    int key_idx = srijan_resolve_key(sender_id, receiver_id);
    if (key_idx < 0 || !ctx->key_loaded[key_idx]) {
        Serial.printf("[SRIJAN] SEAL ERROR: No key for link 0x%02X ↔ 0x%02X\n",
                      sender_id, receiver_id);
        return false;
    }

    // ── Build header ─────────────────────────────────────────────
    memset(out_frame, 0, sizeof(SrijanSecureFrame));
    out_frame->header.magic_byte     = SRIJAN_MAGIC_BYTE;
    out_frame->header.packet_type_ver = (SRIJAN_VERSION << 4) | (packet_type & 0x0F);
    out_frame->header.sender_id      = sender_id;
    out_frame->header.receiver_id    = receiver_id;
    out_frame->header.sequence_id    = ++ctx->outbound_seq;
    out_frame->header.timestamp_epoch = srijan_get_epoch(ctx);
    out_frame->payload_len           = (uint16_t)payload_len;

    // ── Construct deterministic nonce (Decision D3) ──────────────
    uint8_t nonce[SRIJAN_GCM_NONCE_LEN];
    construct_nonce(&out_frame->header, nonce);

    // ── AES-128-GCM Encrypt + Authenticate ───────────────────────
    mbedtls_gcm_context gcm;
    mbedtls_gcm_init(&gcm);

    int ret = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES,
                                 ctx->keys[key_idx], 128);
    if (ret != 0) {
        Serial.printf("[SRIJAN] SEAL ERROR: gcm_setkey failed (%d)\n", ret);
        mbedtls_gcm_free(&gcm);
        return false;
    }

    // The header is passed as AAD (Additional Authenticated Data).
    // It is NOT encrypted, but ANY tampering with the header will
    // cause the GCM tag verification to fail on the receiving end.
    ret = mbedtls_gcm_crypt_and_tag(
        &gcm, MBEDTLS_GCM_ENCRYPT,
        payload_len,
        nonce, SRIJAN_GCM_NONCE_LEN,
        (const unsigned char*)&out_frame->header, SRIJAN_HEADER_LEN,  // AAD
        payload, out_frame->ciphertext,                                // plaintext → ciphertext
        SRIJAN_GCM_TAG_LEN, out_frame->gcm_tag                        // output tag
    );

    mbedtls_gcm_free(&gcm);

    if (ret != 0) {
        Serial.printf("[SRIJAN] SEAL ERROR: gcm_crypt_and_tag failed (%d)\n", ret);
        return false;
    }

    return true;
}

// ═══════════════════════════════════════════════════════════════════
// Public: Open (Verify + Decrypt) — Decision D4: Fail-Secure
// ═══════════════════════════════════════════════════════════════════

bool srijan_open(SrijanContext* ctx,
                 const SrijanSecureFrame* in_frame, size_t payload_len,
                 uint8_t my_address, uint8_t* out_payload)
{
    // ── Check 1: Magic byte ──────────────────────────────────────
    if (in_frame->header.magic_byte != SRIJAN_MAGIC_BYTE) {
        Serial.println("[SRIJAN] REJECT: Invalid magic byte");
        ctx->rejected_auth_fail++;
        return false;
    }

    // ── Check 2: Is this packet addressed to us? ─────────────────
    if (in_frame->header.receiver_id != my_address) {
        // Not for us — silently ignore (not a security event)
        return false;
    }

    // ── Check 3: Resolve per-link key from sender_id (D1 + D6) ──
    int key_idx = srijan_resolve_key(in_frame->header.sender_id, my_address);
    if (key_idx < 0 || !ctx->key_loaded[key_idx]) {
        Serial.printf("[SRIJAN] REJECT: No key for sender 0x%02X\n",
                      in_frame->header.sender_id);
        ctx->rejected_auth_fail++;
        return false;
    }

    // ── Check 4: AES-128-GCM Decrypt + Tag Verify ────────────────
    uint8_t nonce[SRIJAN_GCM_NONCE_LEN];
    construct_nonce(&in_frame->header, nonce);

    mbedtls_gcm_context gcm;
    mbedtls_gcm_init(&gcm);

    int ret = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES,
                                 ctx->keys[key_idx], 128);
    if (ret != 0) {
        mbedtls_gcm_free(&gcm);
        ctx->rejected_auth_fail++;
        return false;
    }

    ret = mbedtls_gcm_auth_decrypt(
        &gcm, payload_len,
        nonce, SRIJAN_GCM_NONCE_LEN,
        (const unsigned char*)&in_frame->header, SRIJAN_HEADER_LEN,  // AAD
        in_frame->gcm_tag, SRIJAN_GCM_TAG_LEN,                       // expected tag
        in_frame->ciphertext, out_payload                              // ciphertext → plaintext
    );

    mbedtls_gcm_free(&gcm);

    if (ret != 0) {
        Serial.printf("[SRIJAN] *** AUTHENTICATION FAILED *** sender=0x%02X seq=%lu (err=%d)\n",
                      in_frame->header.sender_id, in_frame->header.sequence_id, ret);
        ctx->rejected_auth_fail++;
        return false;
    }

    // ── Check 5: Timestamp window (+/- 5 minutes) ────────────────
    if (ctx->clock_valid) {
        uint32_t now = srijan_get_epoch(ctx);
        uint32_t pkt_time = in_frame->header.timestamp_epoch;

        // Protect against unsigned underflow
        uint32_t diff = (now >= pkt_time) ? (now - pkt_time) : (pkt_time - now);

        if (diff > SRIJAN_TIME_TOLERANCE_SEC) {
            Serial.printf("[SRIJAN] REJECT: Timestamp out of window. pkt=%lu now=%lu diff=%lu\n",
                          pkt_time, now, diff);
            ctx->rejected_time_window++;
            return false;
        }
    }

    // ── Check 6: Sequence ID replay check ────────────────────────
    uint8_t sender = in_frame->header.sender_id;
    uint32_t incoming_seq = in_frame->header.sequence_id;

    if (incoming_seq <= ctx->highest_seen_seq[sender]) {
        Serial.printf("[SRIJAN] *** REPLAY ATTACK DETECTED *** sender=0x%02X seq=%lu <= %lu\n",
                      sender, incoming_seq, ctx->highest_seen_seq[sender]);
        ctx->rejected_replay++;
        return false;
    }

    // ── All 6 checks passed — accept packet ──────────────────────
    ctx->highest_seen_seq[sender] = incoming_seq;
    ctx->total_accepted++;

    return true;
}

// ═══════════════════════════════════════════════════════════════════
// Boot Sync Handshake Implementation
// ═══════════════════════════════════════════════════════════════════

void srijan_generate_time_request(SrijanContext* ctx,
                                  uint8_t sender_id, uint8_t receiver_id,
                                  SrijanTimeRequest* out_request)
{
    ctx->state = SRIJAN_STATE_RESYNC;
    ctx->pending_challenge = esp_random(); // Hardware TRNG

    out_request->magic_byte     = SRIJAN_MAGIC_BYTE;
    out_request->packet_type    = SRIJAN_PKT_TIME_REQUEST;
    out_request->sender_id      = sender_id;
    out_request->receiver_id    = receiver_id;
    out_request->challenge_nonce = ctx->pending_challenge;

    Serial.printf("[SRIJAN] TIME_REQUEST generated. Challenge: 0x%08lX. State → RESYNC\n",
                  ctx->pending_challenge);
}

bool srijan_handle_time_request(SrijanContext* ctx,
                                const SrijanTimeRequest* in_request,
                                SrijanSecureFrame* out_frame)
{
    if (!ctx->clock_valid) {
        Serial.println("[SRIJAN] Cannot handle TIME_REQUEST — own clock not valid");
        return false;
    }

    // Build the response payload: [challenge_nonce | current_epoch]
    SrijanTimePayload response;
    response.challenge_nonce = in_request->challenge_nonce;
    response.current_epoch   = srijan_get_epoch(ctx);

    Serial.printf("[SRIJAN] Handling TIME_REQUEST from 0x%02X. Challenge: 0x%08lX. Epoch: %lu\n",
                  in_request->sender_id, response.challenge_nonce, response.current_epoch);

    // Seal it with the appropriate per-link key
    // Node B (us) → sender (Node A or C)
    return srijan_seal(ctx,
                       SRIJAN_PKT_TIME_RESPONSE,
                       SRIJAN_NODE_B,            // we are Node B
                       in_request->sender_id,    // responding to the requester
                       (const uint8_t*)&response, sizeof(SrijanTimePayload),
                       out_frame);
}

bool srijan_process_time_response(SrijanContext* ctx, const SrijanSecureFrame* in_frame)
{
    if (ctx->state != SRIJAN_STATE_RESYNC) {
        Serial.println("[SRIJAN] Ignoring TIME_RESPONSE — not in RESYNC state");
        return false;
    }

    // Decrypt (temporarily bypass timestamp/sequence checks since our clock is wrong)
    // We do this by manually running GCM decryption without the replay checks.
    uint8_t sender = in_frame->header.sender_id;
    int key_idx = srijan_resolve_key(sender, in_frame->header.receiver_id);
    if (key_idx < 0 || !ctx->key_loaded[key_idx]) {
        Serial.println("[SRIJAN] TIME_RESPONSE ERROR: No key for this sender");
        return false;
    }

    uint8_t nonce[SRIJAN_GCM_NONCE_LEN];
    construct_nonce(&in_frame->header, nonce);

    SrijanTimePayload response;
    mbedtls_gcm_context gcm;
    mbedtls_gcm_init(&gcm);

    int ret = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES,
                                 ctx->keys[key_idx], 128);
    if (ret == 0) {
        ret = mbedtls_gcm_auth_decrypt(
            &gcm, sizeof(SrijanTimePayload),
            nonce, SRIJAN_GCM_NONCE_LEN,
            (const unsigned char*)&in_frame->header, SRIJAN_HEADER_LEN,
            in_frame->gcm_tag, SRIJAN_GCM_TAG_LEN,
            in_frame->ciphertext, (uint8_t*)&response
        );
    }
    mbedtls_gcm_free(&gcm);

    if (ret != 0) {
        Serial.printf("[SRIJAN] TIME_RESPONSE ERROR: Authentication failed (err=%d)\n", ret);
        return false;
    }

    // Verify challenge nonce — the critical anti-replay check for boot sync
    if (response.challenge_nonce != ctx->pending_challenge) {
        Serial.printf("[SRIJAN] TIME_RESPONSE ERROR: Challenge mismatch! "
                      "Expected 0x%08lX, got 0x%08lX\n",
                      ctx->pending_challenge, response.challenge_nonce);
        return false;
    }

    // All verified — synchronize clock and enter SECURE state
    ctx->epoch_offset = response.current_epoch - (uint32_t)(millis() / 1000);
    ctx->clock_valid = true;
    ctx->outbound_seq = 0;  // Reset sequence counter after resync
    ctx->state = SRIJAN_STATE_SECURE;

    Serial.printf("[SRIJAN] *** BOOT SYNC SUCCESS *** Epoch: %lu. State → SECURE\n",
                  response.current_epoch);
    return true;
}
