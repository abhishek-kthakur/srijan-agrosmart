#include <math.h>
#include <stddef.h>
#include <string.h>
#include "irrigation_ledger.h"

// ── helpers ──────────────────────────────────────────────────────────────

// Wrap-safe "a has reached or passed b" for uptime-second counters.
static bool reached(uint32_t now, uint32_t target)
{
    return (int32_t)(now - target) >= 0;
}

static uint32_t fnv1a(const uint8_t *data, size_t len)
{
    uint32_t h = 2166136261UL;
    for (size_t i = 0; i < len; i++) {
        h ^= data[i];
        h *= 16777619UL;
    }
    return h;
}

static uint32_t compute_checksum(const IrrigationLedger *l)
{
    return fnv1a((const uint8_t *)l, offsetof(IrrigationLedger, checksum));
}

static void copy_id(char *dst, const char *src)
{
    memset(dst, 0, LEDGER_ID_LEN);
    if (src) strncpy(dst, src, LEDGER_ID_LEN - 1);
}

// Ids are stored truncated to LEDGER_ID_LEN-1 characters, so compare that many:
// an over-long id must still match its own stored (truncated) copy.
static bool id_equal(const char *a, const char *b)
{
    return strncmp(a, b, LEDGER_ID_LEN - 1) == 0;
}

static bool id_terminated(const char *id)
{
    return memchr(id, '\0', LEDGER_ID_LEN) != NULL;
}

static bool seen(const IrrigationLedger *l, const char *id)
{
    if (!id || id[0] == '\0') return false;
    for (int i = 0; i < LEDGER_SEEN_IDS; i++) {
        if (l->seen_ids[i][0] != '\0' && id_equal(l->seen_ids[i], id)) return true;
    }
    return false;
}

static void remember(IrrigationLedger *l, const char *id)
{
    if (!id || id[0] == '\0') return;
    copy_id(l->seen_ids[l->seen_next], id);
    l->seen_next = (uint8_t)((l->seen_next + 1) % LEDGER_SEEN_IDS);
}

static float sanitize_litres(float v)
{
    if (isnan(v) || v < 0.0f) return 0.0f;
    if (v > LEDGER_MAX_PLAUSIBLE_L) return 0.0f;       // corrupt: count nothing
    return v;
}

// ── lifecycle / persistence ──────────────────────────────────────────────

void ledger_init(IrrigationLedger *l)
{
    memset(l, 0, sizeof(*l));
    l->magic = LEDGER_MAGIC;
    l->version = LEDGER_VERSION;
}

void ledger_seal(IrrigationLedger *l)
{
    l->magic = LEDGER_MAGIC;
    l->version = LEDGER_VERSION;
    l->checksum = compute_checksum(l);
}

bool ledger_valid(const IrrigationLedger *l)
{
    if (l->magic != LEDGER_MAGIC || l->version != LEDGER_VERSION) return false;
    if (l->checksum != compute_checksum(l)) return false;
    if (isnan(l->daily_total_l) || l->daily_total_l < 0.0f ||
        l->daily_total_l > 10.0f * LEDGER_MAX_PLAUSIBLE_L) return false;
    if (isnan(l->flight_volume_l) || l->flight_volume_l < 0.0f ||
        l->flight_volume_l > LEDGER_MAX_PLAUSIBLE_L) return false;
    if (l->in_flight > 1) return false;
    if (l->seen_next >= LEDGER_SEEN_IDS) return false;
    if (!id_terminated(l->flight_id)) return false;
    for (int i = 0; i < LEDGER_SEEN_IDS; i++) {
        if (!id_terminated(l->seen_ids[i])) return false;
    }
    return true;
}

void ledger_after_restore(IrrigationLedger *l, uint32_t now_s, uint32_t timeout_s)
{
    if (l->in_flight) l->flight_deadline_s = now_s + timeout_s;
    l->cooldown_until_s = 0;
}

// ── day handling ─────────────────────────────────────────────────────────

void ledger_roll_day(IrrigationLedger *l, uint32_t day_number)
{
    if (day_number == 0) return;                       // wall-clock time unknown
    if (l->day_number == 0) {                          // first valid day: adopt, keep total
        l->day_number = day_number;
        return;
    }
    if (day_number != l->day_number) {
        l->day_number = day_number;
        l->daily_total_l = 0.0f;
    }
}

// ── decision support ─────────────────────────────────────────────────────

LedgerGate ledger_gate(const IrrigationLedger *l, float max_daily_l,
                       uint32_t now_s, float *available_l)
{
    float avail = max_daily_l - l->daily_total_l;
    if (avail < 0.0f) avail = 0.0f;
    if (available_l) *available_l = avail;

    if (l->in_flight) return LEDGER_GATE_IN_FLIGHT;
    if (l->cooldown_until_s != 0 && !reached(now_s, l->cooldown_until_s)) return LEDGER_GATE_COOLDOWN;
    if (l->daily_total_l >= max_daily_l) return LEDGER_GATE_DAILY_LIMIT;
    return LEDGER_GATE_OPEN;
}

// ── command / feedback ───────────────────────────────────────────────────

bool ledger_issue(IrrigationLedger *l, const char *id, float volume_l,
                  uint32_t now_s, uint32_t timeout_s)
{
    if (l->in_flight) return false;
    if (!id || id[0] == '\0') return false;
    if (isnan(volume_l) || volume_l <= 0.0f || volume_l > LEDGER_MAX_PLAUSIBLE_L) return false;

    l->in_flight = 1;
    copy_id(l->flight_id, id);
    l->flight_volume_l = volume_l;
    l->flight_deadline_s = now_s + timeout_s;
    l->n_issued++;
    return true;
}

void ledger_cancel(IrrigationLedger *l)
{
    if (!l->in_flight) return;
    l->in_flight = 0;
    l->flight_volume_l = 0.0f;
    l->flight_deadline_s = 0;
    memset(l->flight_id, 0, sizeof(l->flight_id));
    if (l->n_issued > 0) l->n_issued--;
}

bool ledger_abandon(IrrigationLedger *l, const char *id)
{
    if (!l->in_flight || !id || !id_equal(l->flight_id, id)) return false;
    l->in_flight = 0;
    l->flight_volume_l = 0.0f;
    l->flight_deadline_s = 0;
    memset(l->flight_id, 0, sizeof(l->flight_id));     // NOT remembered (see header)
    l->n_timeout++;
    return true;
}

LedgerFeedback ledger_feedback(IrrigationLedger *l, const char *id, float delivered_l)
{
    if (seen(l, id)) {
        l->n_duplicate++;
        return LEDGER_FB_DUPLICATE;
    }

    l->daily_total_l += sanitize_litres(delivered_l);   // water is water, whoever asked for it

    if (l->in_flight && id && id_equal(l->flight_id, id)) {
        l->in_flight = 0;
        l->flight_volume_l = 0.0f;
        l->flight_deadline_s = 0;
        memset(l->flight_id, 0, sizeof(l->flight_id));
        remember(l, id);
        l->n_matched++;
        return LEDGER_FB_MATCHED;
    }

    remember(l, id);
    l->n_unmatched++;
    return LEDGER_FB_UNMATCHED;
}

bool ledger_tick(IrrigationLedger *l, uint32_t now_s)
{
    if (l->in_flight && reached(now_s, l->flight_deadline_s)) {
        l->in_flight = 0;
        l->flight_volume_l = 0.0f;
        l->flight_deadline_s = 0;
        memset(l->flight_id, 0, sizeof(l->flight_id));   // NOT remembered: a late feedback
        l->n_timeout++;                                  // must still be counted as unmatched
        return true;
    }
    return false;
}

void ledger_start_cooldown(IrrigationLedger *l, uint32_t now_s, uint32_t seconds)
{
    uint32_t until = now_s + seconds;
    l->cooldown_until_s = (until == 0) ? 1 : until;      // 0 means "no cool-down"
}
