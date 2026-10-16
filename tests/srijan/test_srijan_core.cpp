// Host test for libraries/SRIJAN_Security/src/srijan.cpp (protocol rules, not the cipher).
#include <stdint.h>
#include <string.h>
#include <map>
#include <string>
#include <vector>
#include <set>
#include "mini_test.h"
#include "srijan.h"
#include "srijan_aes_gcm.h"

// ── test doubles ─────────────────────────────────────────────────────────────

static const SrijanCrypto SOFT = {srijan_soft_gcm_encrypt, srijan_soft_gcm_decrypt};

struct FakeStore {
    std::map<std::string, uint64_t> data;
    bool fail_load = false;       // every load returns ERROR
    bool fail_save = false;       // every save fails
    int  saves = 0;
};

static SrijanStoreResult fs_load(void *u, const char *key, uint64_t *v)
{
    FakeStore *s = (FakeStore *)u;
    if (s->fail_load) return SRIJAN_STORE_ERROR;
    auto it = s->data.find(key);
    if (it == s->data.end()) return SRIJAN_STORE_NOT_FOUND;
    *v = it->second;
    return SRIJAN_STORE_OK;
}

static bool fs_save(void *u, const char *key, uint64_t v)
{
    FakeStore *s = (FakeStore *)u;
    if (s->fail_save) return false;
    s->data[key] = v;
    s->saves++;
    return true;
}

static SrijanStore as_store(FakeStore *s)
{
    SrijanStore st = {fs_load, fs_save, s};
    return st;
}

// One simulated node: its own flash and its own context, "rebootable".
struct Node {
    FakeStore flash;
    SrijanStore store;
    SrijanContext ctx;
    uint8_t id;

    explicit Node(uint8_t node_id) : id(node_id) { store = as_store(&flash); }

    bool boot(const uint8_t *key_ab, const uint8_t *key_bc)
    {
        bool ok = srijan_init(&ctx, id, &SOFT, &store, 0);
        if (key_ab) srijan_set_key(&ctx, SRIJAN_LINK_A_B, key_ab);
        if (key_bc) srijan_set_key(&ctx, SRIJAN_LINK_B_C, key_bc);
        return ok;
    }
};

static uint8_t KEY_AB[16], KEY_BC[16], KEY_OTHER[16];

static void init_keys()
{
    for (int i = 0; i < 16; i++) {
        KEY_AB[i] = (uint8_t)(0x10 + i);
        KEY_BC[i] = (uint8_t)(0x90 + 3 * i);
        KEY_OTHER[i] = (uint8_t)(0x55 ^ i);
    }
}

struct Frame {
    uint8_t b[SRIJAN_MAX_FRAME];
    size_t n = 0;
};

static SrijanResult send(Node &from, uint8_t type, uint8_t flags, uint8_t to,
                         const uint8_t *payload, size_t len, Frame *f)
{
    return srijan_seal(&from.ctx, type, flags, to, payload, len, f->b, sizeof f->b, &f->n);
}

static std::vector<uint8_t> bytes_of(size_t n, uint8_t seed)
{
    std::vector<uint8_t> v(n);
    for (size_t i = 0; i < n; i++) v[i] = (uint8_t)(seed + i * 5);
    return v;
}

// ── tests ────────────────────────────────────────────────────────────────────

TEST(wire_format_matches_an_independent_openssl_reference)
{
    // Reference frames built with Python `cryptography` (OpenSSL) following the spec in
    // srijan.h; this proves the layout, endianness and nonce construction byte for byte.
    init_keys();
    uint8_t key0[16];
    for (int i = 0; i < 16; i++) key0[i] = (uint8_t)i;

    Node a(SRIJAN_NODE_A);
    CHECK(a.boot(key0, NULL));
    uint8_t payload[10];
    for (int i = 0; i < 10; i++) payload[i] = (uint8_t)i;
    Frame f;
    CHECK(send(a, 0x01, 0x00, SRIJAN_NODE_B, payload, 10, &f) == SRIJAN_OK);
    static const char *REF1 =
        "5302010a02000a000100000001000000170e88d2c7c9ce128e9bc910a10427e6df3b54dcc1fd3f37c644";
    char hex[2 * SRIJAN_MAX_FRAME + 1];
    for (size_t i = 0; i < f.n; i++) sprintf(hex + 2 * i, "%02x", f.b[i]);
    CHECK(strcmp(hex, REF1) == 0);

    // Node B -> C emergency stop, boot 7, seq 300, key = 16 x 0xA5.
    uint8_t keyA5[16];
    memset(keyA5, 0xA5, 16);
    Node b(SRIJAN_NODE_B);
    b.flash.data["boot"] = 6;                      // so this boot is #7
    CHECK(b.boot(NULL, keyA5));
    CHECK_EQ(b.ctx.boot_id, 7);
    b.ctx.next_seq = 300;
    CHECK(send(b, 0x02, SRIJAN_FLAG_EMERGENCY, SRIJAN_NODE_C, (const uint8_t *)"STOP", 4, &f) == SRIJAN_OK);
    static const char *REF2 =
        "530202020c040400070000002c0100003a65945c190ebbadd3ff8ad85cd5014e78559047";
    for (size_t i = 0; i < f.n; i++) sprintf(hex + 2 * i, "%02x", f.b[i]);
    CHECK(strcmp(hex, REF2) == 0);
}

TEST(roundtrip_sensor_record_a_to_b)
{
    init_keys();
    Node a(SRIJAN_NODE_A), b(SRIJAN_NODE_B);
    CHECK(a.boot(KEY_AB, NULL));
    CHECK(b.boot(KEY_AB, KEY_BC));
    auto rec = bytes_of(91, 7);                    // size of MasterSensorRecord
    Frame f;
    CHECK(send(a, 0x01, 0, SRIJAN_NODE_B, rec.data(), rec.size(), &f) == SRIJAN_OK);
    CHECK_EQ(f.n, 91 + SRIJAN_MIN_FRAME);
    SrijanMessage m;
    CHECK(srijan_open(&b.ctx, f.b, f.n, &m) == SRIJAN_OK);
    CHECK_EQ(m.type, 0x01);
    CHECK_EQ(m.sender, SRIJAN_NODE_A);
    CHECK_EQ(m.receiver, SRIJAN_NODE_B);
    CHECK_EQ(m.length, 91);
    CHECK(memcmp(m.payload, rec.data(), 91) == 0);
    // payload is not visible on the wire
    CHECK(memcmp(&f.b[SRIJAN_HEADER_LEN], rec.data(), 91) != 0);
}

TEST(roundtrip_command_and_feedback_between_b_and_c)
{
    init_keys();
    Node b(SRIJAN_NODE_B), c(SRIJAN_NODE_C);
    CHECK(b.boot(KEY_AB, KEY_BC));
    CHECK(c.boot(NULL, KEY_BC));
    auto cmd = bytes_of(31, 1);
    Frame f;
    SrijanMessage m;
    CHECK(send(b, SRIJAN_TYPE_COMMAND, 0x01, SRIJAN_NODE_C, cmd.data(), cmd.size(), &f) == SRIJAN_OK);
    CHECK(srijan_open(&c.ctx, f.b, f.n, &m) == SRIJAN_OK);
    CHECK_EQ(m.flags, 0x01);
    auto fb = bytes_of(41, 9);
    CHECK(send(c, SRIJAN_TYPE_COMPLETE, 0, SRIJAN_NODE_B, fb.data(), fb.size(), &f) == SRIJAN_OK);
    CHECK(srijan_open(&b.ctx, f.b, f.n, &m) == SRIJAN_OK);
    CHECK(memcmp(m.payload, fb.data(), 41) == 0);
}

TEST(empty_and_maximum_payloads_work_and_oversize_is_refused)
{
    init_keys();
    Node a(SRIJAN_NODE_A), b(SRIJAN_NODE_B);
    a.boot(KEY_AB, NULL); b.boot(KEY_AB, KEY_BC);
    Frame f;
    SrijanMessage m;
    CHECK(send(a, 0x05, 0, SRIJAN_NODE_B, NULL, 0, &f) == SRIJAN_OK);
    CHECK(srijan_open(&b.ctx, f.b, f.n, &m) == SRIJAN_OK);
    CHECK_EQ(m.length, 0);
    auto big = bytes_of(SRIJAN_MAX_PAYLOAD, 3);
    CHECK(send(a, 0x01, 0, SRIJAN_NODE_B, big.data(), big.size(), &f) == SRIJAN_OK);
    CHECK_EQ(f.n, SRIJAN_MAX_FRAME);
    CHECK(srijan_open(&b.ctx, f.b, f.n, &m) == SRIJAN_OK);
    CHECK(memcmp(m.payload, big.data(), big.size()) == 0);
    auto huge = bytes_of(SRIJAN_MAX_PAYLOAD + 1, 3);
    CHECK(send(a, 0x01, 0, SRIJAN_NODE_B, huge.data(), huge.size(), &f) == SRIJAN_ERR_TOO_BIG);
}

TEST(every_single_byte_change_is_rejected)
{
    init_keys();
    Node a(SRIJAN_NODE_A), b(SRIJAN_NODE_B);
    a.boot(KEY_AB, NULL); b.boot(KEY_AB, KEY_BC);
    auto rec = bytes_of(91, 7);
    Frame f;
    CHECK(send(a, 0x01, 0, SRIJAN_NODE_B, rec.data(), rec.size(), &f) == SRIJAN_OK);
    for (size_t i = 0; i < f.n; i++) {
        for (int bit = 0; bit < 8; bit++) {
            Frame t = f;
            t.b[i] ^= (uint8_t)(1 << bit);
            SrijanMessage m;
            CHECK(srijan_open(&b.ctx, t.b, t.n, &m) != SRIJAN_OK);
        }
    }
    CHECK_EQ(b.ctx.stats.accepted, 0);
    SrijanMessage m;
    CHECK(srijan_open(&b.ctx, f.b, f.n, &m) == SRIJAN_OK);     // the genuine frame still works
}

TEST(header_fields_are_authenticated)
{
    init_keys();
    Node a(SRIJAN_NODE_A), b(SRIJAN_NODE_B);
    a.boot(KEY_AB, NULL); b.boot(KEY_AB, KEY_BC);
    auto rec = bytes_of(20, 4);
    Frame f;
    send(a, 0x01, 0x00, SRIJAN_NODE_B, rec.data(), rec.size(), &f);
    SrijanMessage m;
    Frame t = f;
    t.b[2] = 0x02;                                  // pretend it is a pump command
    CHECK(srijan_open(&b.ctx, t.b, t.n, &m) == SRIJAN_ERR_AUTH);
    t = f;
    t.b[5] = SRIJAN_FLAG_EMERGENCY;                 // pretend it is an emergency
    CHECK(srijan_open(&b.ctx, t.b, t.n, &m) == SRIJAN_ERR_AUTH);
    t = f;
    t.b[8] ^= 1;                                    // boot_id
    CHECK(srijan_open(&b.ctx, t.b, t.n, &m) == SRIJAN_ERR_AUTH);
    t = f;
    t.b[12] ^= 1;                                   // seq
    CHECK(srijan_open(&b.ctx, t.b, t.n, &m) == SRIJAN_ERR_AUTH);
}

TEST(wrong_key_and_unknown_links_are_rejected)
{
    init_keys();
    Node a(SRIJAN_NODE_A), b(SRIJAN_NODE_B), c(SRIJAN_NODE_C);
    a.boot(KEY_OTHER, NULL);                        // A holds the wrong key
    b.boot(KEY_AB, KEY_BC);
    c.boot(NULL, KEY_BC);
    auto rec = bytes_of(20, 4);
    Frame f;
    SrijanMessage m;
    send(a, 0x01, 0, SRIJAN_NODE_B, rec.data(), rec.size(), &f);
    CHECK(srijan_open(&b.ctx, f.b, f.n, &m) == SRIJAN_ERR_AUTH);
    // A and C do not share a link at all
    CHECK(send(a, 0x01, 0, SRIJAN_NODE_C, rec.data(), rec.size(), &f) == SRIJAN_ERR_NO_KEY);
    // A node without the key for a link cannot send on it
    CHECK(send(c, 0x01, 0, SRIJAN_NODE_B, rec.data(), rec.size(), &f) == SRIJAN_OK);
    CHECK(send(c, 0x01, 0, SRIJAN_NODE_A, rec.data(), rec.size(), &f) == SRIJAN_ERR_NO_KEY);
    // B has no key for C -> A traffic mix-up: a C->B frame opened by a node with only A_B
    Node b2(SRIJAN_NODE_B);
    b2.boot(KEY_AB, NULL);
    send(c, 0x01, 0, SRIJAN_NODE_B, rec.data(), rec.size(), &f);
    CHECK(srijan_open(&b2.ctx, f.b, f.n, &m) == SRIJAN_ERR_NO_KEY);
}

TEST(frames_for_other_nodes_are_ignored_quietly)
{
    init_keys();
    Node b(SRIJAN_NODE_B), c(SRIJAN_NODE_C), a(SRIJAN_NODE_A);
    b.boot(KEY_AB, KEY_BC); c.boot(NULL, KEY_BC); a.boot(KEY_AB, NULL);
    auto p = bytes_of(10, 1);
    Frame f;
    SrijanMessage m;
    send(b, SRIJAN_TYPE_COMMAND, 0, SRIJAN_NODE_C, p.data(), p.size(), &f);
    CHECK(srijan_open(&a.ctx, f.b, f.n, &m) == SRIJAN_ERR_NOT_FOR_ME);
    CHECK_EQ(a.ctx.stats.rejected_auth + a.ctx.stats.rejected_no_key + a.ctx.stats.rejected_format, 0);
}

TEST(a_frame_cannot_be_reflected_back_or_cross_direction)
{
    init_keys();
    Node a(SRIJAN_NODE_A), b(SRIJAN_NODE_B);
    a.boot(KEY_AB, NULL); b.boot(KEY_AB, KEY_BC);
    auto p = bytes_of(30, 1);
    Frame f;
    SrijanMessage m;
    send(a, 0x01, 0, SRIJAN_NODE_B, p.data(), p.size(), &f);
    // The sender receiving its own frame is "not for me".
    CHECK(srijan_open(&a.ctx, f.b, f.n, &m) == SRIJAN_ERR_NOT_FOR_ME);
    // Rewriting sender/receiver to turn an A->B frame into a B->A frame fails authentication.
    Frame t = f;
    t.b[3] = SRIJAN_NODE_B;
    t.b[4] = SRIJAN_NODE_A;
    CHECK(srijan_open(&a.ctx, t.b, t.n, &m) == SRIJAN_ERR_AUTH);
}

TEST(replay_of_the_same_frame_is_rejected_and_gaps_are_fine)
{
    init_keys();
    Node a(SRIJAN_NODE_A), b(SRIJAN_NODE_B);
    a.boot(KEY_AB, NULL); b.boot(KEY_AB, KEY_BC);
    auto p = bytes_of(30, 1);
    Frame f1, f2, f3;
    SrijanMessage m;
    send(a, 0x01, 0, SRIJAN_NODE_B, p.data(), p.size(), &f1);   // seq 1
    send(a, 0x01, 0, SRIJAN_NODE_B, p.data(), p.size(), &f2);   // seq 2 (assume lost on air)
    send(a, 0x01, 0, SRIJAN_NODE_B, p.data(), p.size(), &f3);   // seq 3
    CHECK(srijan_open(&b.ctx, f1.b, f1.n, &m) == SRIJAN_OK);
    CHECK(srijan_open(&b.ctx, f1.b, f1.n, &m) == SRIJAN_ERR_REPLAY);
    CHECK(srijan_open(&b.ctx, f3.b, f3.n, &m) == SRIJAN_OK);    // skipping seq 2 is normal for LoRa
    CHECK(srijan_open(&b.ctx, f2.b, f2.n, &m) == SRIJAN_ERR_REPLAY);   // late arrival of an older one
    CHECK_EQ(b.ctx.stats.rejected_replay, 2);
}

TEST(a_replayed_frame_reports_its_genuine_header_so_an_ack_can_be_resent)
{
    init_keys();
    Node b(SRIJAN_NODE_B), c(SRIJAN_NODE_C);
    b.boot(KEY_AB, KEY_BC); c.boot(NULL, KEY_BC);
    auto cmd = bytes_of(31, 1);
    Frame f;
    SrijanMessage m;
    send(b, SRIJAN_TYPE_COMMAND, 0x01, SRIJAN_NODE_C, cmd.data(), cmd.size(), &f);
    CHECK(srijan_open(&c.ctx, f.b, f.n, &m) == SRIJAN_OK);
    uint32_t seq = m.seq;
    memset(&m, 0, sizeof m);
    CHECK(srijan_open(&c.ctx, f.b, f.n, &m) == SRIJAN_ERR_REPLAY);       // the retransmission
    CHECK_EQ(m.seq, seq);
    CHECK_EQ(m.type, SRIJAN_TYPE_COMMAND);
    CHECK_EQ(m.sender, SRIJAN_NODE_B);
    CHECK_EQ(m.length, 0);                                               // never releases the payload again
    // A forged frame must NOT get this treatment: nothing is reported for an AUTH failure.
    Frame t = f;
    t.b[20] ^= 0x40;
    memset(&m, 0, sizeof m);
    CHECK(srijan_open(&c.ctx, t.b, t.n, &m) == SRIJAN_ERR_AUTH);
    CHECK_EQ(m.seq, 0);
}

TEST(boot_counter_increments_persistently_and_nonces_never_repeat)
{
    init_keys();
    Node a(SRIJAN_NODE_A);
    std::set<std::string> nonces;
    auto p = bytes_of(16, 1);
    for (int reboot = 1; reboot <= 4; reboot++) {
        CHECK(a.boot(KEY_AB, NULL));
        CHECK_EQ(a.ctx.boot_id, reboot);
        for (int i = 0; i < 40; i++) {
            Frame f;
            CHECK(send(a, 0x01, 0, SRIJAN_NODE_B, p.data(), p.size(), &f) == SRIJAN_OK);
            // nonce inputs are sender, receiver, boot_id, seq = header bytes 3,4,8..15
            std::string n((const char *)&f.b[3], 2);
            n += std::string((const char *)&f.b[8], 8);
            CHECK(nonces.insert(n).second);                    // never seen before
        }
    }
    CHECK_EQ(nonces.size(), 160);
}

TEST(reboot_without_a_clock_still_gives_fresh_nonces)
{
    // The old design reused (seq, timestamp 0) after every reboot. Same plaintext, same key,
    // reboot, same first message: the ciphertext must differ.
    init_keys();
    Node a(SRIJAN_NODE_A);
    auto p = bytes_of(40, 2);
    Frame f1, f2;
    a.boot(KEY_AB, NULL);
    send(a, 0x01, 0, SRIJAN_NODE_B, p.data(), p.size(), &f1);
    a.boot(KEY_AB, NULL);
    send(a, 0x01, 0, SRIJAN_NODE_B, p.data(), p.size(), &f2);
    CHECK(memcmp(&f1.b[SRIJAN_HEADER_LEN], &f2.b[SRIJAN_HEADER_LEN], 40) != 0);
}

TEST(newer_sender_boot_invalidates_all_older_frames)
{
    init_keys();
    Node a(SRIJAN_NODE_A), b(SRIJAN_NODE_B);
    b.boot(KEY_AB, KEY_BC);
    auto p = bytes_of(20, 1);
    Frame old1, new1;
    SrijanMessage m;
    a.boot(KEY_AB, NULL);
    send(a, 0x01, 0, SRIJAN_NODE_B, p.data(), p.size(), &old1);
    for (int i = 0; i < 5; i++) { Frame t; send(a, 0x01, 0, SRIJAN_NODE_B, p.data(), p.size(), &t); }
    a.boot(KEY_AB, NULL);                                       // A rebooted: seq restarts at 1
    send(a, 0x01, 0, SRIJAN_NODE_B, p.data(), p.size(), &new1);
    CHECK(srijan_open(&b.ctx, new1.b, new1.n, &m) == SRIJAN_OK);   // seq 1 of boot 2 is accepted ...
    CHECK(srijan_open(&b.ctx, old1.b, old1.n, &m) == SRIJAN_ERR_REPLAY);   // ... old boot is dead
}

TEST(command_replay_is_rejected_even_after_the_receiver_reboots)
{
    init_keys();
    Node b(SRIJAN_NODE_B), c(SRIJAN_NODE_C);
    b.boot(KEY_AB, KEY_BC);
    c.boot(NULL, KEY_BC);
    auto cmd = bytes_of(31, 1);
    Frame f;
    SrijanMessage m;
    send(b, SRIJAN_TYPE_COMMAND, 0, SRIJAN_NODE_C, cmd.data(), cmd.size(), &f);
    CHECK(srijan_open(&c.ctx, f.b, f.n, &m) == SRIJAN_OK);
    c.boot(NULL, KEY_BC);                                       // Node C loses power and restarts
    CHECK(srijan_open(&c.ctx, f.b, f.n, &m) == SRIJAN_ERR_REPLAY);   // the captured command is dead
    Frame f2;
    send(b, SRIJAN_TYPE_COMMAND, 0, SRIJAN_NODE_C, cmd.data(), cmd.size(), &f2);
    CHECK(srijan_open(&c.ctx, f2.b, f2.n, &m) == SRIJAN_OK);    // a fresh command still works
}

TEST(old_boot_frames_stay_dead_after_receiver_reboot_even_for_sensor_data)
{
    init_keys();
    Node a(SRIJAN_NODE_A), b(SRIJAN_NODE_B);
    auto p = bytes_of(20, 1);
    Frame stale, fresh;
    SrijanMessage m;
    a.boot(KEY_AB, NULL);
    send(a, 0x01, 0, SRIJAN_NODE_B, p.data(), p.size(), &stale);
    b.boot(KEY_AB, KEY_BC);
    srijan_open(&b.ctx, stale.b, stale.n, &m);
    a.boot(KEY_AB, NULL);                                       // A restarts: boot 2
    send(a, 0x01, 0, SRIJAN_NODE_B, p.data(), p.size(), &fresh);
    CHECK(srijan_open(&b.ctx, fresh.b, fresh.n, &m) == SRIJAN_OK);
    b.boot(KEY_AB, KEY_BC);                                     // B restarts
    CHECK(srijan_open(&b.ctx, stale.b, stale.n, &m) == SRIJAN_ERR_REPLAY);
}

TEST(flash_failure_on_a_command_fails_closed_but_never_blocks_an_emergency_stop)
{
    init_keys();
    Node b(SRIJAN_NODE_B), c(SRIJAN_NODE_C);
    b.boot(KEY_AB, KEY_BC);
    c.boot(NULL, KEY_BC);
    auto cmd = bytes_of(31, 1);
    Frame f, stop;
    SrijanMessage m;
    send(b, SRIJAN_TYPE_COMMAND, 0, SRIJAN_NODE_C, cmd.data(), cmd.size(), &f);
    send(b, SRIJAN_TYPE_COMMAND, SRIJAN_FLAG_EMERGENCY, SRIJAN_NODE_C, cmd.data(), 4, &stop);
    c.flash.fail_save = true;
    CHECK(srijan_open(&c.ctx, f.b, f.n, &m) == SRIJAN_ERR_STORE);        // pump stays off
    CHECK(srijan_open(&c.ctx, stop.b, stop.n, &m) == SRIJAN_OK);         // stop is always honoured
    CHECK(m.flags & SRIJAN_FLAG_EMERGENCY);
}

TEST(an_emergency_stop_never_waits_for_a_flash_write_but_is_still_not_replayable)
{
    init_keys();
    Node b(SRIJAN_NODE_B), c(SRIJAN_NODE_C);
    b.boot(KEY_AB, KEY_BC);
    c.boot(NULL, KEY_BC);
    auto cmd = bytes_of(31, 1);
    Frame first, stop;
    SrijanMessage m;
    send(b, SRIJAN_TYPE_COMMAND, 0, SRIJAN_NODE_C, cmd.data(), cmd.size(), &first);
    CHECK(srijan_open(&c.ctx, first.b, first.n, &m) == SRIJAN_OK);       // ordinary command: persisted
    int saves_before = c.flash.saves;
    send(b, SRIJAN_TYPE_COMMAND, SRIJAN_FLAG_EMERGENCY, SRIJAN_NODE_C, cmd.data(), 4, &stop);
    CHECK(srijan_open(&c.ctx, stop.b, stop.n, &m) == SRIJAN_OK);
    CHECK_EQ(c.flash.saves, saves_before);                               // no flash write on the stop path
    CHECK(m.flags & SRIJAN_FLAG_EMERGENCY);
    CHECK(srijan_open(&c.ctx, stop.b, stop.n, &m) == SRIJAN_ERR_REPLAY); // still not replayable in this boot
    Frame next;
    send(b, SRIJAN_TYPE_COMMAND, 0, SRIJAN_NODE_C, cmd.data(), cmd.size(), &next);
    CHECK(srijan_open(&c.ctx, next.b, next.n, &m) == SRIJAN_OK);         // the next command makes the floor durable
    CHECK(c.flash.saves > saves_before);
}

TEST(unreadable_flash_rejects_commands_from_a_new_peer_but_not_emergencies)
{
    init_keys();
    Node b(SRIJAN_NODE_B), c(SRIJAN_NODE_C);
    b.boot(KEY_AB, KEY_BC);
    c.boot(NULL, KEY_BC);
    auto cmd = bytes_of(31, 1);
    Frame f, stop;
    SrijanMessage m;
    send(b, SRIJAN_TYPE_COMMAND, 0, SRIJAN_NODE_C, cmd.data(), cmd.size(), &f);
    send(b, SRIJAN_TYPE_COMMAND, SRIJAN_FLAG_EMERGENCY, SRIJAN_NODE_C, cmd.data(), 4, &stop);
    c.flash.fail_load = true;
    CHECK(srijan_open(&c.ctx, f.b, f.n, &m) == SRIJAN_ERR_STORE);
    CHECK(srijan_open(&c.ctx, stop.b, stop.n, &m) == SRIJAN_OK);
}

TEST(a_node_that_cannot_persist_its_boot_counter_refuses_to_send)
{
    init_keys();
    Node a(SRIJAN_NODE_A);
    a.flash.fail_save = true;
    CHECK(a.boot(KEY_AB, NULL));                                // init only reads; it can still start
    auto p = bytes_of(10, 1);
    Frame f;
    CHECK(send(a, 0x01, 0, SRIJAN_NODE_B, p.data(), p.size(), &f) == SRIJAN_ERR_STATE);   // first seal needs the save
    CHECK(a.ctx.state == SRIJAN_STATE_FAULT);
    a.flash.fail_save = false;                                  // even if flash recovers, this boot stays silent
    CHECK(send(a, 0x01, 0, SRIJAN_NODE_B, p.data(), p.size(), &f) == SRIJAN_ERR_STATE);

    Node a2(SRIJAN_NODE_A);
    a2.flash.fail_load = true;                                  // unreadable counter: cannot prove freshness
    CHECK(!a2.boot(KEY_AB, NULL));
    CHECK(send(a2, 0x01, 0, SRIJAN_NODE_B, p.data(), p.size(), &f) == SRIJAN_ERR_STATE);

    Node a3(SRIJAN_NODE_A);
    a3.flash.data["boot"] = 0xFFFFFFFEull;                      // counter exhausted
    CHECK(!a3.boot(KEY_AB, NULL));
}

TEST(brownout_reboot_loops_cost_no_flash_writes_until_the_first_transmission)
{
    init_keys();
    Node a(SRIJAN_NODE_A);
    a.flash.data["boot"] = 41;
    for (int i = 0; i < 1000; i++) CHECK(a.boot(KEY_AB, NULL));  // 1000 resets before any packet
    CHECK_EQ(a.flash.saves, 0);
    CHECK_EQ(a.flash.data["boot"], 41);                         // stored counter untouched
    auto p = bytes_of(10, 1);
    Frame f;
    CHECK(send(a, 0x01, 0, SRIJAN_NODE_B, p.data(), p.size(), &f) == SRIJAN_OK);
    CHECK_EQ(a.flash.saves, 1);                                 // exactly one write, before the first frame
    CHECK_EQ(a.flash.data["boot"], 42);
    for (int i = 0; i < 50; i++) send(a, 0x01, 0, SRIJAN_NODE_B, p.data(), p.size(), &f);
    CHECK_EQ(a.flash.saves, 1);                                 // later frames never touch flash
    CHECK_EQ(a.ctx.boot_id, 42);
}

TEST(an_erased_node_starts_from_a_random_counter_not_from_one)
{
    init_keys();
    auto start_with = [](uint32_t seed) {
        SrijanContext ctx;
        FakeStore flash;                                        // empty = brand new or erased
        SrijanStore st = as_store(&flash);
        CHECK(srijan_init(&ctx, SRIJAN_NODE_A, &SOFT, &st, seed));
        return ctx.boot_id;
    };
    CHECK_EQ(start_with(0), 1);                                 // seed 0 is allowed (deterministic tests)
    CHECK(start_with(0x12345678u) == 0x12345679u);
    CHECK(start_with(0xFFFFFFFFu) == 0x80000000u);              // masked to 31 bits, +1
    CHECK(start_with(0x80000000u) == 1);                        // top bit dropped
    for (uint32_t seed = 1; seed < 100000; seed += 997) {       // always leaves a huge headroom
        uint32_t b = start_with(seed * 40009u);
        CHECK(b >= 1 && b <= 0x80000000u);
    }
    // A store that HAS a counter ignores the seed.
    SrijanContext ctx;
    FakeStore flash;
    flash.data["boot"] = 99;
    SrijanStore st = as_store(&flash);
    CHECK(srijan_init(&ctx, SRIJAN_NODE_A, &SOFT, &st, 0xDEADBEEFu));
    CHECK_EQ(ctx.boot_id, 100);
}

TEST(secure_zero_clears_memory)
{
    uint8_t buf[64];
    memset(buf, 0xA5, sizeof buf);
    srijan_secure_zero(buf, sizeof buf);
    for (size_t i = 0; i < sizeof buf; i++) CHECK_EQ(buf[i], 0);
    srijan_secure_zero(buf, 0);                                 // zero length is harmless
}

TEST(sequence_exhaustion_is_refused_not_wrapped)
{
    init_keys();
    Node a(SRIJAN_NODE_A);
    a.boot(KEY_AB, NULL);
    a.ctx.next_seq = 0xFFFFFFFEu;
    auto p = bytes_of(10, 1);
    Frame f;
    CHECK(send(a, 0x01, 0, SRIJAN_NODE_B, p.data(), p.size(), &f) == SRIJAN_OK);
    CHECK(send(a, 0x01, 0, SRIJAN_NODE_B, p.data(), p.size(), &f) == SRIJAN_ERR_SEQ_EXHAUSTED);
}

TEST(small_output_buffer_and_bad_arguments_are_handled)
{
    init_keys();
    Node a(SRIJAN_NODE_A);
    a.boot(KEY_AB, NULL);
    auto p = bytes_of(50, 1);
    uint8_t out[40];
    size_t n = 0;
    CHECK(srijan_seal(&a.ctx, 1, 0, SRIJAN_NODE_B, p.data(), p.size(), out, sizeof out, &n) == SRIJAN_ERR_TOO_BIG);
    CHECK(srijan_seal(&a.ctx, 1, 0, SRIJAN_NODE_B, NULL, 5, out, sizeof out, &n) != SRIJAN_OK);
    CHECK_EQ(a.ctx.next_seq, 1);                                // failed seals consume no sequence number
}

TEST(malformed_frames_are_rejected_without_touching_state)
{
    init_keys();
    Node a(SRIJAN_NODE_A), b(SRIJAN_NODE_B);
    a.boot(KEY_AB, NULL); b.boot(KEY_AB, KEY_BC);
    auto p = bytes_of(30, 1);
    Frame f;
    SrijanMessage m;
    send(a, 0x01, 0, SRIJAN_NODE_B, p.data(), p.size(), &f);
    CHECK(srijan_open(&b.ctx, f.b, 0, &m) == SRIJAN_ERR_FORMAT);
    CHECK(srijan_open(&b.ctx, f.b, SRIJAN_MIN_FRAME - 1, &m) == SRIJAN_ERR_FORMAT);
    CHECK(srijan_open(&b.ctx, f.b, f.n - 1, &m) == SRIJAN_ERR_FORMAT);     // length field disagrees
    CHECK(srijan_open(&b.ctx, NULL, 50, &m) == SRIJAN_ERR_FORMAT);
    Frame t = f;
    t.b[0] = 0x00;
    CHECK(srijan_open(&b.ctx, t.b, t.n, &m) == SRIJAN_ERR_FORMAT);
    t = f;
    t.b[1] = 1;                                                 // old protocol version
    CHECK(srijan_open(&b.ctx, t.b, t.n, &m) == SRIJAN_ERR_FORMAT);
    uint8_t huge[SRIJAN_MAX_FRAME + 10] = {0};
    CHECK(srijan_open(&b.ctx, huge, sizeof huge, &m) == SRIJAN_ERR_FORMAT);
    CHECK_EQ(b.ctx.stats.accepted, 0);
    CHECK(srijan_open(&b.ctx, f.b, f.n, &m) == SRIJAN_OK);                 // still works afterwards
}

TEST(senders_are_tracked_independently)
{
    init_keys();
    Node a(SRIJAN_NODE_A), b(SRIJAN_NODE_B), c(SRIJAN_NODE_C);
    a.boot(KEY_AB, NULL); b.boot(KEY_AB, KEY_BC); c.boot(NULL, KEY_BC);
    auto p = bytes_of(20, 1);
    Frame fa, fc;
    SrijanMessage m;
    for (int i = 0; i < 5; i++) send(a, 0x01, 0, SRIJAN_NODE_B, p.data(), p.size(), &fa);   // A at seq 5
    send(c, 0x05, 0, SRIJAN_NODE_B, p.data(), p.size(), &fc);                              // C at seq 1
    CHECK(srijan_open(&b.ctx, fa.b, fa.n, &m) == SRIJAN_OK);
    CHECK(srijan_open(&b.ctx, fc.b, fc.n, &m) == SRIJAN_OK);    // C's seq 1 is not judged against A's 5
}

TEST(random_garbage_and_mutated_frames_are_never_accepted_and_never_crash)
{
    init_keys();
    Node a(SRIJAN_NODE_A), b(SRIJAN_NODE_B);
    a.boot(KEY_AB, NULL); b.boot(KEY_AB, KEY_BC);
    auto p = bytes_of(91, 7);
    Frame good;
    send(a, 0x01, 0, SRIJAN_NODE_B, p.data(), p.size(), &good);

    uint32_t s = 12345;
    auto rnd = [&s]() { s = s * 1664525u + 1013904223u; return s >> 8; };
    for (int i = 0; i < 20000; i++) {
        Frame t;
        t.n = rnd() % (SRIJAN_MAX_FRAME + 40);
        for (size_t k = 0; k < t.n && k < sizeof t.b; k++) t.b[k] = (uint8_t)rnd();
        if (t.n > sizeof t.b) t.n = sizeof t.b;
        if (i % 2 == 0 && t.n >= 2) { t.b[0] = SRIJAN_MAGIC; t.b[1] = SRIJAN_VERSION; }
        SrijanMessage m;
        CHECK(srijan_open(&b.ctx, t.b, t.n, &m) != SRIJAN_OK);
    }
    for (int i = 0; i < 5000; i++) {                            // valid frame with a few random bytes changed
        Frame t = good;
        int flips = 1 + (int)(rnd() % 3);
        for (int k = 0; k < flips; k++) t.b[rnd() % t.n] ^= (uint8_t)(1 + rnd() % 255);
        SrijanMessage m;
        CHECK(srijan_open(&b.ctx, t.b, t.n, &m) != SRIJAN_OK);
    }
    CHECK_EQ(b.ctx.stats.accepted, 0);
}

TEST(the_all_zero_placeholder_key_is_refused)
{
    SrijanContext ctx;
    FakeStore flash;
    SrijanStore st = as_store(&flash);
    CHECK(srijan_init(&ctx, SRIJAN_NODE_A, &SOFT, &st, 0));
    uint8_t zero[16] = {0};
    CHECK(!srijan_set_key(&ctx, SRIJAN_LINK_A_B, zero));
    auto p = bytes_of(10, 1);
    Frame f;
    SrijanResult r = srijan_seal(&ctx, 1, 0, SRIJAN_NODE_B, p.data(), p.size(), f.b, sizeof f.b, &f.n);
    CHECK(r == SRIJAN_ERR_NO_KEY);                              // cannot seal with an unprovisioned link
    init_keys();
    CHECK(srijan_set_key(&ctx, SRIJAN_LINK_A_B, KEY_AB));
}

TEST(result_names_exist_for_logging)
{
    CHECK(strcmp(srijan_result_name(SRIJAN_OK), "OK") == 0);
    CHECK(strcmp(srijan_result_name(SRIJAN_ERR_AUTH), "AUTH_FAIL") == 0);
    CHECK(strcmp(srijan_result_name(SRIJAN_ERR_REPLAY), "REPLAY") == 0);
}

int main()
{
    RUN(wire_format_matches_an_independent_openssl_reference);
    RUN(roundtrip_sensor_record_a_to_b);
    RUN(roundtrip_command_and_feedback_between_b_and_c);
    RUN(empty_and_maximum_payloads_work_and_oversize_is_refused);
    RUN(every_single_byte_change_is_rejected);
    RUN(header_fields_are_authenticated);
    RUN(wrong_key_and_unknown_links_are_rejected);
    RUN(frames_for_other_nodes_are_ignored_quietly);
    RUN(a_frame_cannot_be_reflected_back_or_cross_direction);
    RUN(replay_of_the_same_frame_is_rejected_and_gaps_are_fine);
    RUN(a_replayed_frame_reports_its_genuine_header_so_an_ack_can_be_resent);
    RUN(boot_counter_increments_persistently_and_nonces_never_repeat);
    RUN(reboot_without_a_clock_still_gives_fresh_nonces);
    RUN(newer_sender_boot_invalidates_all_older_frames);
    RUN(command_replay_is_rejected_even_after_the_receiver_reboots);
    RUN(old_boot_frames_stay_dead_after_receiver_reboot_even_for_sensor_data);
    RUN(flash_failure_on_a_command_fails_closed_but_never_blocks_an_emergency_stop);
    RUN(an_emergency_stop_never_waits_for_a_flash_write_but_is_still_not_replayable);
    RUN(unreadable_flash_rejects_commands_from_a_new_peer_but_not_emergencies);
    RUN(a_node_that_cannot_persist_its_boot_counter_refuses_to_send);
    RUN(brownout_reboot_loops_cost_no_flash_writes_until_the_first_transmission);
    RUN(an_erased_node_starts_from_a_random_counter_not_from_one);
    RUN(secure_zero_clears_memory);
    RUN(sequence_exhaustion_is_refused_not_wrapped);
    RUN(small_output_buffer_and_bad_arguments_are_handled);
    RUN(malformed_frames_are_rejected_without_touching_state);
    RUN(senders_are_tracked_independently);
    RUN(random_garbage_and_mutated_frames_are_never_accepted_and_never_crash);
    RUN(the_all_zero_placeholder_key_is_refused);
    RUN(result_names_exist_for_logging);
    return TEST_SUMMARY();
}
