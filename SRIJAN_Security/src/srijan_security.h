#ifndef SRIJAN_SECURITY_H
#define SRIJAN_SECURITY_H

/**
 * @file    srijan_security.h
 * @brief   SRIJAN (Secure Reliable Industrial Joint Application Network)
 *          Proprietary security layer for AgroSmart IoT nodes.
 *
 * Architecture:
 *   - AES-128-GCM for encryption + authentication (ESP32 hardware-accelerated)
 *   - Per-Link Keys: KEY_A_B, KEY_B_C, KEY_PICO_B (threat domain isolation)
 *   - Sequence ID + RTC Timestamp (two-factor anti-replay)
 *   - Boot Sync Challenge Handshake (power-loss clock recovery)
 *   - Keys stored in Encrypted NVS (never in source code)
 *
 * Design reference: SRIJAN_Security_Specification.md
 */

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

// ═══════════════════════════════════════════════════════════════════
// Constants
// ═══════════════════════════════════════════════════════════════════

#define SRIJAN_MAGIC_BYTE       0x53    // 'S' for SRIJAN
#define SRIJAN_VERSION          0x01

#define SRIJAN_AES_KEY_LEN      16      // 128-bit AES key
#define SRIJAN_GCM_TAG_LEN      16      // 128-bit authentication tag
#define SRIJAN_GCM_NONCE_LEN    12      // 96-bit IV (constructed, never transmitted)
#define SRIJAN_HEADER_LEN       12      // Unencrypted header size
#define SRIJAN_CHALLENGE_LEN    4       // 32-bit random nonce for boot sync

// Maximum payload size we will ever encrypt.
// Sized to fit MasterSensorRecord (~120 bytes), the largest struct in the system.
#define SRIJAN_MAX_PAYLOAD_SIZE 128

// Anti-replay: timestamp must be within +/- this many seconds of local clock
#define SRIJAN_TIME_TOLERANCE_SEC 300   // 5 minutes

// ═══════════════════════════════════════════════════════════════════
// Node Addresses (mirrored from lora_protocol.h for independence)
// ═══════════════════════════════════════════════════════════════════

#define SRIJAN_NODE_A    0x0A
#define SRIJAN_NODE_B    0x02
#define SRIJAN_NODE_C    0x0C
#define SRIJAN_NODE_PICO 0x01

// ═══════════════════════════════════════════════════════════════════
// Packet Types (bottom 4 bits of packet_type_ver field)
// ═══════════════════════════════════════════════════════════════════

#define SRIJAN_PKT_SENSOR_DATA          0x01  // Node A → B: soil telemetry
#define SRIJAN_PKT_IRRIGATION_COMMAND   0x02  // Node B → C: pump command
#define SRIJAN_PKT_IRRIGATION_COMPLETE  0x03  // Node C → B: pump feedback
#define SRIJAN_PKT_HEARTBEAT            0x04  // Node C → B: alive ping
#define SRIJAN_PKT_EMERGENCY_STOP       0x05  // Node B → C: immediate halt
#define SRIJAN_PKT_UART_COMMAND         0x06  // Pi Pico → B: manual override
#define SRIJAN_PKT_TIME_REQUEST         0xFE  // Node A/C → B: boot sync request (plaintext)
#define SRIJAN_PKT_TIME_RESPONSE        0xFF  // Node B → A/C: boot sync reply (encrypted)

// ═══════════════════════════════════════════════════════════════════
// Per-Link Key Identifiers (for NVS storage and key selection)
// ═══════════════════════════════════════════════════════════════════

typedef enum {
    SRIJAN_KEY_A_B    = 0,  // Protects Node A ↔ Node B conduit
    SRIJAN_KEY_B_C    = 1,  // Protects Node B ↔ Node C conduit
    SRIJAN_KEY_PICO_B = 2,  // Protects Pi Pico ↔ Node B conduit
    SRIJAN_KEY_COUNT  = 3
} SrijanKeyId_t;

// ═══════════════════════════════════════════════════════════════════
// Security State Machine
// ═══════════════════════════════════════════════════════════════════

typedef enum {
    SRIJAN_STATE_BOOT    = 0,  // Just powered on, initializing
    SRIJAN_STATE_RESYNC  = 1,  // Clock invalid, waiting for TIME_RESPONSE from Node B
    SRIJAN_STATE_SECURE  = 2   // Clock synced, keys loaded, fully operational
} SrijanState_t;

// ═══════════════════════════════════════════════════════════════════
// SRIJAN Secure Frame (The Packet Structure)
// ═══════════════════════════════════════════════════════════════════

// 12-Byte unencrypted header (authenticated via GCM AAD — tamper-proof)
typedef struct {
    uint8_t  magic_byte;         // Always SRIJAN_MAGIC_BYTE (0x53)
    uint8_t  packet_type_ver;    // Hi nibble: version, Lo nibble: packet type
    uint8_t  sender_id;          // Who sent this (selects which key to use)
    uint8_t  receiver_id;        // Who should receive this
    uint32_t sequence_id;        // Strictly increasing counter (anti-replay)
    uint32_t timestamp_epoch;    // Unix epoch seconds (anti-replay time window)
} __attribute__((packed)) SrijanHeader;

// The complete over-the-air/wire frame
typedef struct {
    SrijanHeader header;                              // 12 bytes (plaintext but authenticated)
    uint8_t      ciphertext[SRIJAN_MAX_PAYLOAD_SIZE]; // Variable length encrypted payload
    uint8_t      gcm_tag[SRIJAN_GCM_TAG_LEN];        // 16 bytes authentication tag
    uint16_t     payload_len;                         // Actual ciphertext length (not transmitted OTA,
                                                      // used internally to know how many bytes are valid)
} __attribute__((packed)) SrijanSecureFrame;

// 8-byte plaintext boot sync request (NOT encrypted — see specification)
typedef struct {
    uint8_t  magic_byte;     // SRIJAN_MAGIC_BYTE
    uint8_t  packet_type;    // SRIJAN_PKT_TIME_REQUEST
    uint8_t  sender_id;
    uint8_t  receiver_id;
    uint32_t challenge_nonce; // Random 32-bit value from esp_random()
} __attribute__((packed)) SrijanTimeRequest;

// Time response payload (encrypted inside a SrijanSecureFrame)
typedef struct {
    uint32_t challenge_nonce;  // Echo back the exact nonce the requester sent
    uint32_t current_epoch;    // Node B's current RTC time
} __attribute__((packed)) SrijanTimePayload;

// ═══════════════════════════════════════════════════════════════════
// Runtime Security Context (one per node instance)
// ═══════════════════════════════════════════════════════════════════

typedef struct {
    SrijanState_t state;

    // Per-link keys loaded from NVS (up to SRIJAN_KEY_COUNT)
    // A given node only loads the keys relevant to its links.
    // Node A loads: KEY_A_B only
    // Node B loads: KEY_A_B + KEY_B_C + KEY_PICO_B
    // Node C loads: KEY_B_C only
    uint8_t keys[SRIJAN_KEY_COUNT][SRIJAN_AES_KEY_LEN];
    bool    key_loaded[SRIJAN_KEY_COUNT];

    // Outbound sequence counter (strictly increasing, never resets except on boot sync)
    uint32_t outbound_seq;

    // Inbound replay memory: highest accepted sequence ID per peer
    uint32_t highest_seen_seq[256]; // Indexed by sender_id (sparse but simple)

    // Boot sync state
    uint32_t pending_challenge;  // The random nonce we sent in TIME_REQUEST

    // Clock offset: for nodes without hardware RTC (Node A, Node C)
    // true_epoch = (millis() / 1000) + epoch_offset
    uint32_t epoch_offset;
    bool     clock_valid;

    // Security monitoring counters
    uint32_t rejected_auth_fail;     // GCM tag verification failures
    uint32_t rejected_replay;        // Sequence ID replay attempts
    uint32_t rejected_time_window;   // Timestamp out of range
    uint32_t total_accepted;         // Successfully verified packets
} SrijanContext;

// ═══════════════════════════════════════════════════════════════════
// Core API
// ═══════════════════════════════════════════════════════════════════

/**
 * @brief Initialize the SRIJAN security context.
 *        Must be called once at boot before any other SRIJAN function.
 *        Does NOT load keys — call srijan_load_key() or srijan_set_key() next.
 *
 * @param ctx  Pointer to the security context to initialize
 */
void srijan_init(SrijanContext* ctx);

/**
 * @brief Load a per-link AES-128 key from ESP32 Encrypted NVS.
 *
 * @param ctx     Security context
 * @param key_id  Which key to load (KEY_A_B, KEY_B_C, or KEY_PICO_B)
 * @return true if key was found and loaded from NVS
 */
bool srijan_load_key_from_nvs(SrijanContext* ctx, SrijanKeyId_t key_id);

/**
 * @brief Directly set a per-link AES-128 key (for testing or provisioning).
 *        In production, use srijan_load_key_from_nvs() instead.
 *
 * @param ctx       Security context
 * @param key_id    Which key slot to set
 * @param key_data  16-byte AES key
 */
void srijan_set_key(SrijanContext* ctx, SrijanKeyId_t key_id, const uint8_t key_data[SRIJAN_AES_KEY_LEN]);

/**
 * @brief Set the clock as valid (Node B calls this after NTP sync).
 *
 * @param ctx           Security context
 * @param current_epoch Current Unix epoch time from RTC/NTP
 */
void srijan_set_clock(SrijanContext* ctx, uint32_t current_epoch);

/**
 * @brief Get the current epoch time from the SRIJAN context.
 *        For Node B: reads from RTC. For Node A/C: uses millis() + offset.
 *
 * @param ctx  Security context
 * @return Current Unix epoch seconds, or 0 if clock is not valid
 */
uint32_t srijan_get_epoch(const SrijanContext* ctx);

// ═══════════════════════════════════════════════════════════════════
// Encrypt & Authenticate (Sealing)
// ═══════════════════════════════════════════════════════════════════

/**
 * @brief Encrypt and authenticate a payload, producing a SRIJAN Secure Frame.
 *
 * Selects the correct per-link key based on (sender_id, receiver_id).
 * Increments the outbound sequence counter.
 * Constructs the GCM nonce deterministically from the header fields.
 *
 * @param ctx          Security context (must have the relevant key loaded)
 * @param packet_type  One of the SRIJAN_PKT_* constants
 * @param sender_id    This node's address
 * @param receiver_id  Destination node's address
 * @param payload      Raw struct bytes to encrypt
 * @param payload_len  Size of payload in bytes
 * @param out_frame    Output: the sealed secure frame
 * @return true on success, false if key not loaded or payload too large
 */
bool srijan_seal(SrijanContext* ctx,
                 uint8_t packet_type, uint8_t sender_id, uint8_t receiver_id,
                 const uint8_t* payload, size_t payload_len,
                 SrijanSecureFrame* out_frame);

// ═══════════════════════════════════════════════════════════════════
// Verify & Decrypt (Opening)
// ═══════════════════════════════════════════════════════════════════

/**
 * @brief Verify and decrypt an incoming SRIJAN Secure Frame.
 *
 * Performs all security checks in order:
 *   1. Magic byte validation
 *   2. Receiver address check (is this packet for us?)
 *   3. Per-link key selection based on sender_id
 *   4. AES-128-GCM decryption + tag verification
 *   5. Timestamp window check (+/- SRIJAN_TIME_TOLERANCE_SEC)
 *   6. Sequence ID replay check (must be strictly greater than last seen)
 *
 * On any failure: increments the appropriate rejection counter and returns false.
 * On success: updates highest_seen_seq and total_accepted counters.
 *
 * @param ctx           Security context
 * @param in_frame      The received secure frame
 * @param payload_len   Expected payload size (caller knows this from packet_type)
 * @param my_address    This node's address (for receiver check)
 * @param out_payload   Buffer to receive decrypted payload (must be >= payload_len)
 * @return true if all checks pass, false on any security violation
 */
bool srijan_open(SrijanContext* ctx,
                 const SrijanSecureFrame* in_frame, size_t payload_len,
                 uint8_t my_address, uint8_t* out_payload);

// ═══════════════════════════════════════════════════════════════════
// Boot Sync Handshake (Power Loss Recovery)
// ═══════════════════════════════════════════════════════════════════

/**
 * @brief (Node A/C) Generate a plaintext TIME_REQUEST.
 *        Transitions state to SRIJAN_STATE_RESYNC.
 *        Stores the challenge nonce internally for later verification.
 *
 * @param ctx          Security context
 * @param sender_id    This node's address
 * @param receiver_id  Node B's address (SRIJAN_NODE_B)
 * @param out_request  Output: the 8-byte plaintext time request
 */
void srijan_generate_time_request(SrijanContext* ctx,
                                  uint8_t sender_id, uint8_t receiver_id,
                                  SrijanTimeRequest* out_request);

/**
 * @brief (Node B) Handle an incoming TIME_REQUEST.
 *        Reads the challenge nonce, packages it with the current RTC time,
 *        and produces an encrypted TIME_RESPONSE using the per-link key.
 *
 * @param ctx          Security context (must have clock_valid = true)
 * @param in_request   The received plaintext TIME_REQUEST
 * @param out_frame    Output: encrypted TIME_RESPONSE as a SrijanSecureFrame
 * @return true on success, false if clock invalid or key not loaded
 */
bool srijan_handle_time_request(SrijanContext* ctx,
                                const SrijanTimeRequest* in_request,
                                SrijanSecureFrame* out_frame);

/**
 * @brief (Node A/C) Process an incoming TIME_RESPONSE.
 *        Decrypts, verifies GCM tag, checks challenge nonce matches.
 *        On success: updates clock offset and transitions to SRIJAN_STATE_SECURE.
 *
 * @param ctx       Security context
 * @param in_frame  The received encrypted TIME_RESPONSE
 * @return true if challenge verified and clock synchronized
 */
bool srijan_process_time_response(SrijanContext* ctx, const SrijanSecureFrame* in_frame);

// ═══════════════════════════════════════════════════════════════════
// Key Selection Helper (Internal, exposed for testing)
// ═══════════════════════════════════════════════════════════════════

/**
 * @brief Determine which per-link key to use for a given sender/receiver pair.
 *
 * @param sender_id    Sender node address
 * @param receiver_id  Receiver node address
 * @return The SrijanKeyId_t to use, or -1 if the link is unknown
 */
int srijan_resolve_key(uint8_t sender_id, uint8_t receiver_id);

#endif // SRIJAN_SECURITY_H
