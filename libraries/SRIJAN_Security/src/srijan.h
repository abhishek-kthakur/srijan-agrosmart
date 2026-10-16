#pragma once

#include <stddef.h>
#include <stdint.h>

// ═══════════════════════════════════════════════════════════════════════════
// SRIJAN - Secure Reliable Industrial Joint Application Network (protocol v2)
//
// Authenticated encryption for the AgroSmart radio links (Node A <-> B, B <-> C).
// Pure logic: no Arduino, FreeRTOS or crypto-library includes, so every rule is
// unit-tested on a PC. The crypto engine and the persistent store are plugged in
// (srijan_esp32.cpp supplies the ESP32 hardware AES and NVS versions).
//
// Wire frame (all multi-byte fields little-endian), 32..192 bytes:
//
//   offset size  field
//   0      1     magic     0x53 'S'
//   1      1     version   2
//   2      1     type      full 8-bit packet type (same values as PacketType)
//   3      1     sender    node address
//   4      1     receiver  node address
//   5      1     flags     FLAG_* bits (retry, emergency, ack-required)
//   6      2     length    payload length in bytes
//   8      4     boot_id   sender's boot counter (persistent, +1 every boot)
//   12     4     seq       sender's per-boot message counter, starts at 1
//   16     len   ciphertext  AES-128-GCM of the payload
//   16+len 16    tag       GCM authentication tag
//
// The 16 header bytes are the GCM "additional authenticated data": readable on
// air, but any change makes the tag fail. The 12-byte nonce is
//   [sender][receiver][boot_id x4][seq x4][0][0]
// and is never transmitted separately. A nonce is used at most once per key
// because (sender, boot_id, seq) never repeats: seq only increases within a boot
// and boot_id is persisted and incremented before the first message of each boot.
// If the boot counter cannot be persisted the node REFUSES to send (fail-closed)
// instead of risking nonce reuse, which would break AES-GCM completely.
//
// Replay protection: a frame is accepted only if (boot_id, seq) is strictly
// greater than the last accepted pair from that sender. Commands and pump
// feedback are persisted write-ahead, so a captured command cannot be replayed
// after the receiver reboots. No wall-clock time is needed anywhere.
// ═══════════════════════════════════════════════════════════════════════════

#define SRIJAN_MAGIC          0x53
#define SRIJAN_VERSION        2
#define SRIJAN_KEY_LEN        16
#define SRIJAN_TAG_LEN        16
#define SRIJAN_NONCE_LEN      12
#define SRIJAN_HEADER_LEN     16
#define SRIJAN_MAX_PAYLOAD    160
#define SRIJAN_MAX_FRAME      (SRIJAN_HEADER_LEN + SRIJAN_MAX_PAYLOAD + SRIJAN_TAG_LEN)   // 192, LoRa limit is 255
#define SRIJAN_MIN_FRAME      (SRIJAN_HEADER_LEN + SRIJAN_TAG_LEN)

// Node addresses and the types that matter to the protocol (same values as
// lora_protocol.h / enums.h; asserted equal by the firmware integration).
#define SRIJAN_NODE_A         0x0A
#define SRIJAN_NODE_B         0x02
#define SRIJAN_NODE_C         0x0C

#define SRIJAN_TYPE_COMMAND   0x02   // Node B -> C irrigation command (replay floor persisted)
#define SRIJAN_TYPE_COMPLETE  0x04   // Node C -> B pump feedback      (replay floor persisted)
#define SRIJAN_FLAG_EMERGENCY 0x04   // an authenticated emergency stop is honoured even if flash fails

#define SRIJAN_MAX_PEERS      3

enum SrijanLink {
    SRIJAN_LINK_A_B = 0,
    SRIJAN_LINK_B_C = 1,
    SRIJAN_LINK_COUNT = 2
};

enum SrijanState {
    SRIJAN_STATE_UNINIT = 0,
    SRIJAN_STATE_READY,
    SRIJAN_STATE_FAULT          // boot counter could not be loaded/saved: sending is disabled
};

enum SrijanResult {
    SRIJAN_OK = 0,
    SRIJAN_ERR_STATE,           // not initialised or in FAULT
    SRIJAN_ERR_NO_KEY,          // no key for this link / unknown peer
    SRIJAN_ERR_TOO_BIG,         // payload or output buffer too small
    SRIJAN_ERR_SEQ_EXHAUSTED,   // 2^32 messages in one boot (reboot to continue)
    SRIJAN_ERR_CRYPTO,          // crypto engine failure
    SRIJAN_ERR_FORMAT,          // not a SRIJAN v2 frame / inconsistent length
    SRIJAN_ERR_NOT_FOR_ME,      // addressed to another node (not a security event)
    SRIJAN_ERR_AUTH,            // tag mismatch: wrong key, corrupted or forged
    SRIJAN_ERR_REPLAY,          // (boot_id, seq) not newer than the last accepted
    SRIJAN_ERR_STORE            // could not persist the replay floor of a command
};

// ── Pluggable crypto engine: AES-128-GCM with a 96-bit nonce ────────────────
struct SrijanCrypto {
    // Returns 0 on success.
    int (*encrypt)(const uint8_t key[16], const uint8_t nonce[12],
                   const uint8_t *aad, size_t aad_len,
                   const uint8_t *in, size_t len, uint8_t *out, uint8_t tag[16]);
    // Returns 0 only if the tag verifies; must not release plaintext otherwise.
    int (*decrypt)(const uint8_t key[16], const uint8_t nonce[12],
                   const uint8_t *aad, size_t aad_len,
                   const uint8_t *in, size_t len, const uint8_t tag[16], uint8_t *out);
};

// ── Pluggable persistent store (NVS on the ESP32) ───────────────────────────
enum SrijanStoreResult { SRIJAN_STORE_OK = 0, SRIJAN_STORE_NOT_FOUND, SRIJAN_STORE_ERROR };

struct SrijanStore {
    SrijanStoreResult (*load)(void *user, const char *key, uint64_t *value);
    bool              (*save)(void *user, const char *key, uint64_t value);   // true = durably written
    void *user;
};

struct SrijanPeer {
    uint8_t  used;
    uint8_t  loaded;            // floor read from the store yet?
    uint8_t  sender;
    uint32_t boot;              // last accepted boot_id
    uint32_t seq;               // last accepted seq within that boot
};

struct SrijanStats {
    uint32_t sealed;
    uint32_t accepted;
    uint32_t rejected_format;
    uint32_t rejected_no_key;
    uint32_t rejected_auth;
    uint32_t rejected_replay;
    uint32_t rejected_store;
};

struct SrijanContext {
    const SrijanCrypto *crypto;
    const SrijanStore  *store;
    uint8_t     node_id;
    SrijanState state;
    uint32_t    boot_id;        // this boot's counter (>= 1)
    uint8_t     boot_persisted; // boot_id saved to the store yet? (done by the first seal)
    uint32_t    next_seq;       // next outgoing seq (>= 1)
    uint8_t     keys[SRIJAN_LINK_COUNT][SRIJAN_KEY_LEN];
    uint8_t     key_set[SRIJAN_LINK_COUNT];
    SrijanPeer  peers[SRIJAN_MAX_PEERS];
    SrijanStats stats;
};

// A verified, decrypted message.
struct SrijanMessage {
    uint8_t  type;
    uint8_t  flags;
    uint8_t  sender;
    uint8_t  receiver;
    uint32_t boot_id;
    uint32_t seq;
    uint16_t length;
    uint8_t  payload[SRIJAN_MAX_PAYLOAD];
};

// Thread safety: a SrijanContext is NOT thread-safe. Own it from exactly one task (on
// Node B that is lora_task) and never call seal/open for the same context from two.
//
// Initialise: read the boot counter and take the next value as this boot's boot_id. It is
// made durable by the FIRST srijan_seal() of the boot, not here: a node that brown-out
// reboots over and over before it ever transmits therefore writes no flash at all. Returns
// false (state FAULT, sending disabled) if the counter cannot be read.
//
// `fresh_seed` (use a hardware random number) seeds the counter when the store has none,
// i.e. a brand-new or erased node. Without it an erased node would restart at boot_id 1 and
// repeat nonces it used before the erase, which breaks AES-GCM. The seed is masked to 31
// bits so a counter never starts near the top of its range.
bool srijan_init(SrijanContext *ctx, uint8_t node_id,
                 const SrijanCrypto *crypto, const SrijanStore *store, uint32_t fresh_seed);

// Zero memory in a way the compiler may not optimise away (a plain memset of a buffer that
// is about to go out of scope is routinely deleted as a "dead store").
void srijan_secure_zero(void *ptr, size_t len);

// Install a link key. Returns false (and installs nothing) for an all-zero key: that is the
// placeholder in srijan_keys.h.example, and a node must not silently run with it.
bool srijan_set_key(SrijanContext *ctx, SrijanLink link, const uint8_t key[SRIJAN_KEY_LEN]);

// Which link a (sender, receiver) pair uses, or -1 if it is not a valid pair.
int srijan_resolve_link(uint8_t sender, uint8_t receiver);

// Encrypt + authenticate `payload` into a complete frame in `out`.
SrijanResult srijan_seal(SrijanContext *ctx, uint8_t type, uint8_t flags, uint8_t receiver,
                         const uint8_t *payload, size_t payload_len,
                         uint8_t *out, size_t out_cap, size_t *out_len);

// Parse, authenticate, decrypt and replay-check a received frame. `msg` is meaningful
// only when SRIJAN_OK is returned, with one exception: on SRIJAN_ERR_REPLAY the frame
// WAS authentic, so msg->type/flags/sender/receiver/boot_id/seq are filled (length 0, no
// payload) to let the caller recognise a retransmission and re-send an ACK.
SrijanResult srijan_open(SrijanContext *ctx, const uint8_t *frame, size_t frame_len,
                         SrijanMessage *msg);

const char *srijan_result_name(SrijanResult r);
