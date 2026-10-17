// Host test for libraries/SRIJAN_Security/src/srijan_challenge.cpp
#include <stdint.h>
#include <vector>
#include "mini_test.h"
#include "srijan_challenge.h"

// Deterministic pseudo-random source for the simulations.
static uint32_t g_rng = 0x1234ABCDu;
static uint32_t rnd()
{
    g_rng = g_rng * 1664525u + 1013904223u;
    return g_rng;
}

TEST(a_fresh_issuer_has_a_valid_current_token_and_no_previous)
{
    ChallengeIssuer c;
    challenge_issuer_init(&c, 0xDEADBEEFu);
    CHECK(c.current != 0);
    CHECK_EQ(c.previous, 0);
    CHECK(challenge_issuer_accepts(&c, c.current));
    CHECK(!challenge_issuer_accepts(&c, 0));                     // token 0 is never valid, even with previous == 0
    CHECK(!challenge_issuer_accepts(&c, 12345));
}

TEST(a_zero_random_value_is_never_used_as_a_token)
{
    ChallengeIssuer c;
    challenge_issuer_init(&c, 0);
    CHECK(c.current != 0);
    uint32_t t = challenge_issuer_rotate(&c, 0);
    CHECK(t != 0);
    CHECK_EQ(t, c.current);
}

TEST(only_the_current_and_the_previous_token_are_accepted)
{
    ChallengeIssuer c;
    challenge_issuer_init(&c, 111);
    uint32_t t1 = c.current;
    uint32_t t2 = challenge_issuer_rotate(&c, 222);
    CHECK(challenge_issuer_accepts(&c, t2));
    CHECK(challenge_issuer_accepts(&c, t1));                     // previous still valid
    uint32_t t3 = challenge_issuer_rotate(&c, 333);
    CHECK(challenge_issuer_accepts(&c, t3));
    CHECK(challenge_issuer_accepts(&c, t2));
    CHECK(!challenge_issuer_accepts(&c, t1));                    // two periods old: expired
    challenge_issuer_rotate(&c, 444);
    CHECK(!challenge_issuer_accepts(&c, t2));
}

TEST(rotation_never_repeats_a_recent_token_even_with_a_stuck_random_source)
{
    ChallengeIssuer c;
    challenge_issuer_init(&c, 7);
    uint32_t seen_prev = 0;
    for (int i = 0; i < 1000; i++) {
        uint32_t before = c.current;
        uint32_t t = challenge_issuer_rotate(&c, 7);            // the random source returns the same value every time
        CHECK(t != 0);
        CHECK(t != before);
        CHECK(t != seen_prev);
        CHECK_EQ(c.previous, before);
        seen_prev = before;
    }
}

TEST(holder_returns_nothing_until_a_token_was_heard)
{
    ChallengeHolder h;
    challenge_holder_init(&h);
    uint32_t t = 99;
    CHECK(!challenge_holder_get(&h, 1000, 100000, &t));
    CHECK_EQ(t, 99);                                             // output untouched on failure
}

TEST(holder_expires_old_tokens_and_replaces_them_with_newer_ones)
{
    ChallengeHolder h;
    challenge_holder_init(&h);
    challenge_holder_update(&h, 0xAAAA, 10000);
    uint32_t t = 0;
    CHECK(challenge_holder_get(&h, 10000, 100000, &t));
    CHECK_EQ(t, 0xAAAA);
    CHECK(challenge_holder_get(&h, 110000, 100000, &t));         // exactly at the limit: still valid
    CHECK(!challenge_holder_get(&h, 110001, 100000, &t));        // one ms past: refused
    challenge_holder_update(&h, 0xBBBB, 120000);
    CHECK(challenge_holder_get(&h, 130000, 100000, &t));
    CHECK_EQ(t, 0xBBBB);
}

TEST(holder_ignores_a_zero_token_from_a_node_on_old_firmware)
{
    ChallengeHolder h;
    challenge_holder_init(&h);
    challenge_holder_update(&h, 0, 5000);
    uint32_t t = 0;
    CHECK(!challenge_holder_get(&h, 5000, 100000, &t));
    challenge_holder_update(&h, 0x1111, 6000);
    challenge_holder_update(&h, 0, 7000);                        // a later zero must not wipe a good token
    CHECK(challenge_holder_get(&h, 7000, 100000, &t));
    CHECK_EQ(t, 0x1111);
}

TEST(holder_age_is_correct_across_the_millis_wraparound)
{
    ChallengeHolder h;
    challenge_holder_init(&h);
    challenge_holder_update(&h, 0xCAFE, 0xFFFFFF00u);            // heard just before millis() wraps
    uint32_t t = 0;
    CHECK(challenge_holder_get(&h, 0x00000100u, 1000, &t));      // 512 ms later, after the wrap
    CHECK(!challenge_holder_get(&h, 0x00001000u, 1000, &t));     // 4.4 s later
}

TEST(simulation_a_live_commander_is_always_accepted_and_a_recording_always_expires)
{
    // Node C: heartbeat every 55-65 s (the real 60 s +/- 5 s jitter). Node B hears each one with 85 %
    // probability and sends a command every 7 s using the 100 s freshness limit. For three simulated
    // days: every command B actually sends must be accepted, and a token recorded from a command and
    // replayed after two or more further heartbeats must be rejected.
    ChallengeIssuer c;
    challenge_issuer_init(&c, rnd());
    ChallengeHolder h;
    challenge_holder_init(&h);
    const uint32_t MAX_AGE_MS = 100000;

    struct Recording { uint32_t token; int rotations_at_record; };
    std::vector<Recording> recordings;

    uint32_t now_ms = 5000;
    uint32_t next_heartbeat_ms = 5000;
    int rotations = 0;
    long sent = 0, withheld = 0, replays_checked = 0;
    const uint32_t END = 3u * 24u * 3600u * 1000u;

    while (now_ms < END) {
        if (now_ms >= next_heartbeat_ms) {
            uint32_t token = challenge_issuer_rotate(&c, rnd());
            rotations++;
            if ((rnd() % 100) < 85) challenge_holder_update(&h, token, now_ms);
            next_heartbeat_ms = now_ms + 55000u + (rnd() % 10001u);
        }
        if (now_ms % 7000u == 0) {
            uint32_t token = 0;
            if (challenge_holder_get(&h, now_ms, MAX_AGE_MS, &token)) {
                CHECK(challenge_issuer_accepts(&c, token));      // a live command is never rejected
                sent++;
                if (recordings.size() < 2000) recordings.push_back({token, rotations});
            } else {
                withheld++;
            }
        }
        // Replay every recording that is at least two heartbeats old.
        if (now_ms % 100000u == 0) {
            for (auto &r : recordings) {
                if (rotations - r.rotations_at_record >= 2) {
                    CHECK(!challenge_issuer_accepts(&c, r.token));
                    replays_checked++;
                }
            }
        }
        now_ms += 1000;
    }
    CHECK(sent > 10000);
    CHECK(replays_checked > 100000);
    CHECK(withheld < sent / 4);                                  // an occasional lost heartbeat only delays, never starves
}

int main()
{
    RUN(a_fresh_issuer_has_a_valid_current_token_and_no_previous);
    RUN(a_zero_random_value_is_never_used_as_a_token);
    RUN(only_the_current_and_the_previous_token_are_accepted);
    RUN(rotation_never_repeats_a_recent_token_even_with_a_stuck_random_source);
    RUN(holder_returns_nothing_until_a_token_was_heard);
    RUN(holder_expires_old_tokens_and_replaces_them_with_newer_ones);
    RUN(holder_ignores_a_zero_token_from_a_node_on_old_firmware);
    RUN(holder_age_is_correct_across_the_millis_wraparound);
    RUN(simulation_a_live_commander_is_always_accepted_and_a_recording_always_expires);
    return TEST_SUMMARY();
}
