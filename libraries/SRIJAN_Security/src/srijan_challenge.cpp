#include "srijan_challenge.h"

// A token must be non-zero and distinct from the two it sits next to. If the random source hands us
// a bad value, step it forward until it is acceptable (cannot loop for more than a few iterations).
static uint32_t pick(uint32_t random, uint32_t avoid_a, uint32_t avoid_b)
{
    uint32_t t = random;
    while (t == 0 || t == avoid_a || t == avoid_b) t += 0x9E3779B9u;  // golden-ratio step
    return t;
}

void challenge_issuer_init(ChallengeIssuer *c, uint32_t random)
{
    c->previous = 0;
    c->current  = pick(random, 0, 0);
}

uint32_t challenge_issuer_rotate(ChallengeIssuer *c, uint32_t random)
{
    const uint32_t old_current  = c->current;
    const uint32_t old_previous = c->previous;  // the token being retired
    c->previous                 = old_current;
    c->current                  = pick(random, old_current, old_previous);
    return c->current;
}

bool challenge_issuer_accepts(const ChallengeIssuer *c, uint32_t token)
{
    if (token == 0) return false;
    return token == c->current || token == c->previous;
}

void challenge_holder_init(ChallengeHolder *h)
{
    h->token    = 0;
    h->heard_ms = 0;
    h->have     = 0;
}

void challenge_holder_update(ChallengeHolder *h, uint32_t token, uint32_t now_ms)
{
    if (token == 0) return;
    h->token    = token;
    h->heard_ms = now_ms;
    h->have     = 1;
}

bool challenge_holder_get(const ChallengeHolder *h, uint32_t now_ms, uint32_t max_age_ms, uint32_t *token)
{
    if (!h->have) return false;
    const uint32_t age = now_ms - h->heard_ms;  // unsigned subtraction: correct across the wrap
    if (age > max_age_ms) return false;
    *token = h->token;
    return true;
}
