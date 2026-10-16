#include <string.h>
#include "srijan.h"

// ── little-endian helpers (explicit, so the wire format never depends on the
//    host's byte order or struct padding) ────────────────────────────────────

static void put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put_u32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static uint16_t get_u16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t get_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void build_nonce(uint8_t nonce[SRIJAN_NONCE_LEN], uint8_t sender, uint8_t receiver,
                        uint32_t boot_id, uint32_t seq)
{
    memset(nonce, 0, SRIJAN_NONCE_LEN);
    nonce[0] = sender;
    nonce[1] = receiver;
    put_u32(&nonce[2], boot_id);
    put_u32(&nonce[6], seq);
}

// Store keys: "boot" for the boot counter, "rf" + two hex digits of the sender for
// that peer's replay floor (value = boot_id << 32 | seq). Short names fit NVS (15 chars).
static void floor_key(char out[5], uint8_t sender)
{
    static const char HEX[] = "0123456789ABCDEF";
    out[0] = 'r';
    out[1] = 'f';
    out[2] = HEX[sender >> 4];
    out[3] = HEX[sender & 0x0F];
    out[4] = '\0';
}

void srijan_secure_zero(void *ptr, size_t len)
{
    volatile uint8_t *p = (volatile uint8_t *)ptr;
    while (len--) *p++ = 0;
}

static bool is_persisted_type(uint8_t type)
{
    return type == SRIJAN_TYPE_COMMAND || type == SRIJAN_TYPE_COMPLETE;
}

// ── public API ───────────────────────────────────────────────────────────────

int srijan_resolve_link(uint8_t sender, uint8_t receiver)
{
    if ((sender == SRIJAN_NODE_A && receiver == SRIJAN_NODE_B) ||
        (sender == SRIJAN_NODE_B && receiver == SRIJAN_NODE_A)) return SRIJAN_LINK_A_B;
    if ((sender == SRIJAN_NODE_B && receiver == SRIJAN_NODE_C) ||
        (sender == SRIJAN_NODE_C && receiver == SRIJAN_NODE_B)) return SRIJAN_LINK_B_C;
    return -1;
}

bool srijan_init(SrijanContext *ctx, uint8_t node_id,
                 const SrijanCrypto *crypto, const SrijanStore *store, uint32_t fresh_seed)
{
    memset(ctx, 0, sizeof(*ctx));
    ctx->node_id = node_id;
    ctx->crypto = crypto;
    ctx->store = store;
    ctx->state = SRIJAN_STATE_FAULT;                  // until proven otherwise

    if (!crypto || !crypto->encrypt || !crypto->decrypt || !store || !store->load || !store->save) {
        return false;
    }

    uint64_t last = 0;
    SrijanStoreResult r = store->load(store->user, "boot", &last);
    if (r == SRIJAN_STORE_ERROR) return false;        // unreadable counter: cannot prove nonce uniqueness
    if (r == SRIJAN_STORE_NOT_FOUND) last = fresh_seed & 0x7FFFFFFFu;   // new or erased node
    if (last >= 0xFFFFFFFEULL) return false;          // counter exhausted: needs re-provisioning

    ctx->boot_id = (uint32_t)last + 1;                // made durable by the first seal
    ctx->boot_persisted = 0;
    ctx->next_seq = 1;
    ctx->state = SRIJAN_STATE_READY;
    return true;
}

bool srijan_set_key(SrijanContext *ctx, SrijanLink link, const uint8_t key[SRIJAN_KEY_LEN])
{
    if ((int)link < 0 || (int)link >= SRIJAN_LINK_COUNT || !key) return false;
    uint8_t any = 0;
    for (int i = 0; i < SRIJAN_KEY_LEN; i++) any |= key[i];
    if (any == 0) return false;                       // unprovisioned placeholder
    memcpy(ctx->keys[link], key, SRIJAN_KEY_LEN);
    ctx->key_set[link] = 1;
    return true;
}

SrijanResult srijan_seal(SrijanContext *ctx, uint8_t type, uint8_t flags, uint8_t receiver,
                         const uint8_t *payload, size_t payload_len,
                         uint8_t *out, size_t out_cap, size_t *out_len)
{
    if (ctx->state != SRIJAN_STATE_READY) return SRIJAN_ERR_STATE;
    if (payload_len > SRIJAN_MAX_PAYLOAD) return SRIJAN_ERR_TOO_BIG;
    if (payload_len > 0 && !payload) return SRIJAN_ERR_FORMAT;
    if (out_cap < SRIJAN_HEADER_LEN + payload_len + SRIJAN_TAG_LEN) return SRIJAN_ERR_TOO_BIG;

    int link = srijan_resolve_link(ctx->node_id, receiver);
    if (link < 0 || !ctx->key_set[link]) return SRIJAN_ERR_NO_KEY;
    if (ctx->next_seq == 0xFFFFFFFFu) return SRIJAN_ERR_SEQ_EXHAUSTED;

    // The boot counter must be durable BEFORE the first frame of this boot leaves the node.
    // Doing it here (not in init) means a node that resets before it ever transmits costs no
    // flash write. If it cannot be saved, a later reboot could reuse this boot_id: refuse.
    if (!ctx->boot_persisted) {
        if (!ctx->store->save(ctx->store->user, "boot", ctx->boot_id)) {
            ctx->state = SRIJAN_STATE_FAULT;
            return SRIJAN_ERR_STATE;
        }
        ctx->boot_persisted = 1;
    }

    uint32_t seq = ctx->next_seq;

    out[0] = SRIJAN_MAGIC;
    out[1] = SRIJAN_VERSION;
    out[2] = type;
    out[3] = ctx->node_id;
    out[4] = receiver;
    out[5] = flags;
    put_u16(&out[6], (uint16_t)payload_len);
    put_u32(&out[8], ctx->boot_id);
    put_u32(&out[12], seq);

    uint8_t nonce[SRIJAN_NONCE_LEN];
    build_nonce(nonce, ctx->node_id, receiver, ctx->boot_id, seq);

    if (ctx->crypto->encrypt(ctx->keys[link], nonce, out, SRIJAN_HEADER_LEN,
                             payload, payload_len,
                             &out[SRIJAN_HEADER_LEN], &out[SRIJAN_HEADER_LEN + payload_len]) != 0) {
        return SRIJAN_ERR_CRYPTO;
    }

    ctx->next_seq = seq + 1;                          // consumed only after a successful seal
    ctx->stats.sealed++;
    *out_len = SRIJAN_HEADER_LEN + payload_len + SRIJAN_TAG_LEN;
    return SRIJAN_OK;
}

static SrijanPeer *find_peer(SrijanContext *ctx, uint8_t sender)
{
    for (int i = 0; i < SRIJAN_MAX_PEERS; i++) {
        if (ctx->peers[i].used && ctx->peers[i].sender == sender) return &ctx->peers[i];
    }
    for (int i = 0; i < SRIJAN_MAX_PEERS; i++) {
        if (!ctx->peers[i].used) {
            memset(&ctx->peers[i], 0, sizeof(ctx->peers[i]));
            ctx->peers[i].used = 1;
            ctx->peers[i].sender = sender;
            return &ctx->peers[i];
        }
    }
    return NULL;
}

SrijanResult srijan_open(SrijanContext *ctx, const uint8_t *frame, size_t frame_len,
                         SrijanMessage *msg)
{
    if (ctx->state == SRIJAN_STATE_UNINIT) return SRIJAN_ERR_STATE;

    // 1. Structure. Nothing here is trusted yet; no state is touched.
    if (!frame || frame_len < SRIJAN_MIN_FRAME || frame_len > SRIJAN_MAX_FRAME ||
        frame[0] != SRIJAN_MAGIC || frame[1] != SRIJAN_VERSION) {
        ctx->stats.rejected_format++;
        return SRIJAN_ERR_FORMAT;
    }
    uint16_t length = get_u16(&frame[6]);
    if ((size_t)length != frame_len - SRIJAN_MIN_FRAME || length > SRIJAN_MAX_PAYLOAD) {
        ctx->stats.rejected_format++;
        return SRIJAN_ERR_FORMAT;
    }

    uint8_t type = frame[2], sender = frame[3], receiver = frame[4], flags = frame[5];
    uint32_t boot = get_u32(&frame[8]);
    uint32_t seq = get_u32(&frame[12]);

    // 2. Is it for us, from a node we share a key with?
    if (receiver != ctx->node_id) return SRIJAN_ERR_NOT_FOR_ME;
    int link = srijan_resolve_link(sender, ctx->node_id);
    if (link < 0 || !ctx->key_set[link]) {
        ctx->stats.rejected_no_key++;
        return SRIJAN_ERR_NO_KEY;
    }

    // 3. Authenticate. Only a frame that passes may influence any state.
    uint8_t nonce[SRIJAN_NONCE_LEN];
    build_nonce(nonce, sender, receiver, boot, seq);
    uint8_t plain[SRIJAN_MAX_PAYLOAD];
    if (ctx->crypto->decrypt(ctx->keys[link], nonce, frame, SRIJAN_HEADER_LEN,
                             &frame[SRIJAN_HEADER_LEN], length,
                             &frame[SRIJAN_HEADER_LEN + length], plain) != 0) {
        ctx->stats.rejected_auth++;
        return SRIJAN_ERR_AUTH;
    }

    // 4. Replay: (boot, seq) must be strictly newer than the last accepted pair.
    SrijanPeer *peer = find_peer(ctx, sender);
    if (!peer) {                                       // cannot track this sender: refuse
        srijan_secure_zero(plain, sizeof(plain));
        ctx->stats.rejected_no_key++;
        return SRIJAN_ERR_NO_KEY;
    }
    const bool emergency = (flags & SRIJAN_FLAG_EMERGENCY) != 0;
    const bool persisted = is_persisted_type(type);

    if (!peer->loaded) {
        char key[5];
        floor_key(key, sender);
        uint64_t stored = 0;
        SrijanStoreResult r = ctx->store->load(ctx->store->user, key, &stored);
        if (r == SRIJAN_STORE_ERROR && persisted && !emergency) {
            srijan_secure_zero(plain, sizeof(plain));
            ctx->stats.rejected_store++;               // cannot prove the command is fresh
            return SRIJAN_ERR_STORE;
        }
        if (r == SRIJAN_STORE_OK) {
            peer->boot = (uint32_t)(stored >> 32);
            peer->seq = (uint32_t)stored;
        }
        if (r != SRIJAN_STORE_ERROR) peer->loaded = 1;
    }
    const bool newer = (boot > peer->boot) || (boot == peer->boot && seq > peer->seq);
    if (!newer) {
        srijan_secure_zero(plain, sizeof(plain));      // authentic plaintext must not linger on the stack
        ctx->stats.rejected_replay++;
        // The tag verified, so these header fields are genuine. Reporting them lets a caller
        // recognise an exact retransmission of the last command (its ACK was probably lost)
        // and re-send the ACK, without ever acting on the command twice. No payload is released.
        msg->type = type;
        msg->flags = flags;
        msg->sender = sender;
        msg->receiver = receiver;
        msg->boot_id = boot;
        msg->seq = seq;
        msg->length = 0;
        return SRIJAN_ERR_REPLAY;
    }

    // 5. Write-ahead persistence. Commands and pump feedback persist on EVERY accept, so the
    //    floor is durable before the message is delivered and a crash or reboot cannot reopen
    //    the replay window. Every other type persists only when the sender's boot_id advances
    //    (a handful of writes per sender restart): after a receiver reboot, frames from an
    //    older sender boot are still rejected.
    //    An emergency-flagged frame is the exception: replaying a stop only stops the pump, and
    //    a flash write (up to tens of ms) must not delay it. Its floor is kept in RAM and is
    //    made durable by the next ordinary command.
    if ((persisted && !emergency) || boot > peer->boot) {
        char key[5];
        floor_key(key, sender);
        uint64_t packed = ((uint64_t)boot << 32) | seq;
        bool ok = ctx->store->save(ctx->store->user, key, packed);
        if (!ok && persisted && !emergency) {
            srijan_secure_zero(plain, sizeof(plain));
            ctx->stats.rejected_store++;
            return SRIJAN_ERR_STORE;
        }
    }

    peer->boot = boot;
    peer->seq = seq;
    ctx->stats.accepted++;

    msg->type = type;
    msg->flags = flags;
    msg->sender = sender;
    msg->receiver = receiver;
    msg->boot_id = boot;
    msg->seq = seq;
    msg->length = length;
    memcpy(msg->payload, plain, length);
    srijan_secure_zero(plain, sizeof(plain));
    return SRIJAN_OK;
}

const char *srijan_result_name(SrijanResult r)
{
    switch (r) {
        case SRIJAN_OK:               return "OK";
        case SRIJAN_ERR_STATE:        return "STATE";
        case SRIJAN_ERR_NO_KEY:       return "NO_KEY";
        case SRIJAN_ERR_TOO_BIG:      return "TOO_BIG";
        case SRIJAN_ERR_SEQ_EXHAUSTED:return "SEQ_EXHAUSTED";
        case SRIJAN_ERR_CRYPTO:       return "CRYPTO";
        case SRIJAN_ERR_FORMAT:       return "FORMAT";
        case SRIJAN_ERR_NOT_FOR_ME:   return "NOT_FOR_ME";
        case SRIJAN_ERR_AUTH:         return "AUTH_FAIL";
        case SRIJAN_ERR_REPLAY:       return "REPLAY";
        case SRIJAN_ERR_STORE:        return "STORE_FAIL";
    }
    return "?";
}
