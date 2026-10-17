#pragma once

#include <stdint.h>

// ═══════════════════════════════════════════════════════════════════════════
// srijan_challenge - command freshness without a clock (closes the jam-and-delay replay).
//
// The attack: someone jams the pump controller (Node C) while recording a genuine command from
// Node B. Node C never saw it, so its replay counter never advanced past it, and replaying the
// recording days later would be accepted. Counters alone cannot stop that; freshness has to come
// from the node that obeys.
//
// The scheme:
//   * Node C (the ISSUER) picks a fresh random 32-bit token for every heartbeat it sends and
//     remembers the current and the previous token.
//   * Node B (the HOLDER) remembers the latest token it heard and when, and stamps it into every
//     irrigation command. It refuses to send a command if its token is too old to still be valid.
//   * Node C accepts a command only if it carries its current or previous token.
//
// A recorded command therefore expires after at most two heartbeat periods (about two minutes),
// with no wall-clock time on either node. Emergency stops are exempt on purpose: a stop must always
// work, and replaying one can only stop the pump.
//
// Pure logic (no Arduino includes) so every rule is unit-tested on a PC.
// ═══════════════════════════════════════════════════════════════════════════

// ── Node C: issues and checks tokens ────────────────────────────────────────
struct ChallengeIssuer {
    uint32_t current;     // token in the most recent heartbeat (never 0)
    uint32_t previous;    // token in the heartbeat before it (0 = none yet, which is never valid)
};

// `random` must come from a hardware random number generator.
void challenge_issuer_init(ChallengeIssuer *c, uint32_t random);

// Start a new heartbeat period: the old current becomes previous, `random` becomes current.
// The new token is never 0 and never equal to the two it replaces. Returns it (put it in the heartbeat).
uint32_t challenge_issuer_rotate(ChallengeIssuer *c, uint32_t random);

// True only for the current or the previous token. Token 0 is never accepted.
bool challenge_issuer_accepts(const ChallengeIssuer *c, uint32_t token);

// ── Node B: remembers the latest token ──────────────────────────────────────
struct ChallengeHolder {
    uint32_t token;
    uint32_t heard_ms;
    uint8_t  have;
};

void challenge_holder_init(ChallengeHolder *h);

// Record a token from a heartbeat. A zero token (a node still on old firmware) is ignored.
void challenge_holder_update(ChallengeHolder *h, uint32_t token, uint32_t now_ms);

// Fetch the token if one was heard no more than `max_age_ms` ago (millis() wrap-safe).
bool challenge_holder_get(const ChallengeHolder *h, uint32_t now_ms, uint32_t max_age_ms,
                          uint32_t *token);
