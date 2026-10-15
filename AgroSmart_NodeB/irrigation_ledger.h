#pragma once

#include <stdint.h>

// ═══════════════════════════════════════════════════════════════════════════
// irrigation_ledger - water accounting and command bookkeeping for Node B.
//
// Pure logic (no Arduino / FreeRTOS includes) so every rule can be unit-tested
// on a PC. decision_task owns the single instance and persists it to NVS.
//
// Replaces the old "pending_volume_l" counter, which was reduced by the
// DELIVERED volume instead of the COMMANDED volume. A partial delivery (time
// limit, fault) left the remainder "pending" forever until the daily limit
// locked irrigation out permanently, and a lost message did the same.
//
// Rules:
//   * At most ONE command is in flight. Auto-irrigation is blocked until its
//     feedback arrives or it times out.
//   * Feedback is matched to the in-flight command by command_id.
//   * Delivered water is counted exactly once toward today's total, whether or
//     not the command was ours (manual dose, late feedback after a timeout).
//   * Duplicate feedback (LoRa retransmit) is recognised by id and ignored.
//   * A command whose feedback never arrives is presumed lost after a deadline
//     and no longer blocks the system.
//   * After a failed cycle a cool-down stops the controller from hammering a
//     faulty pump once a minute.
//
// All "now" values are monotonic UPTIME SECONDS, never wall-clock time, so the
// ledger works even when the RTC is missing or wrong. Only the day number
// (used to reset the daily total) comes from wall-clock time.
// ═══════════════════════════════════════════════════════════════════════════

#define LEDGER_ID_LEN       24      // same as NodeCCommand.command_id
#define LEDGER_SEEN_IDS      8      // recently settled ids kept for duplicate suppression
#define LEDGER_MAGIC        0x4C454447UL   // "LEDG"
#define LEDGER_VERSION      1
#define LEDGER_MAX_PLAUSIBLE_L  100000.0f  // larger "delivered" values are treated as corrupt

struct IrrigationLedger {
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;

    // ── Daily accounting ────────────────────────────────────────────────
    float    daily_total_l;          // litres delivered on `day_number`
    uint32_t day_number;             // 0 = not set yet

    // ── The one in-flight command ───────────────────────────────────────
    uint8_t  in_flight;              // 0 / 1
    char     flight_id[LEDGER_ID_LEN];
    float    flight_volume_l;        // litres commanded
    uint32_t flight_deadline_s;      // uptime second after which it is presumed lost

    // ── Failure back-off ────────────────────────────────────────────────
    uint32_t cooldown_until_s;       // uptime second; 0 = no cool-down

    // ── Duplicate-feedback guard (ring of settled ids) ──────────────────
    char     seen_ids[LEDGER_SEEN_IDS][LEDGER_ID_LEN];
    uint8_t  seen_next;

    // ── Diagnostics counters ────────────────────────────────────────────
    uint32_t n_issued;
    uint32_t n_matched;
    uint32_t n_unmatched;
    uint32_t n_duplicate;
    uint32_t n_timeout;

    uint32_t checksum;               // MUST stay last: covers every byte before it
};

enum LedgerGate {
    LEDGER_GATE_OPEN = 0,
    LEDGER_GATE_IN_FLIGHT,
    LEDGER_GATE_COOLDOWN,
    LEDGER_GATE_DAILY_LIMIT
};

enum LedgerFeedback {
    LEDGER_FB_MATCHED = 0,    // feedback for the in-flight command
    LEDGER_FB_UNMATCHED,      // not the in-flight command (manual dose / late arrival); water still counted
    LEDGER_FB_DUPLICATE       // already settled; ignored
};

// ── Lifecycle / persistence ─────────────────────────────────────────────
void ledger_init(IrrigationLedger *l);
void ledger_seal(IrrigationLedger *l);                 // stamp checksum before persisting
bool ledger_valid(const IrrigationLedger *l);          // magic, version, checksum and sanity
// After loading a valid blob at boot: restart the in-flight deadline from "now"
// (uptime restarted) and drop the cool-down (its clock is gone).
void ledger_after_restore(IrrigationLedger *l, uint32_t now_s, uint32_t timeout_s);

// ── Day handling ────────────────────────────────────────────────────────
// Reset the daily total when the day number changes. day_number 0 (unknown time)
// never resets and never initialises.
void ledger_roll_day(IrrigationLedger *l, uint32_t day_number);

// ── Decision support ────────────────────────────────────────────────────
// Decide whether a NEW automatic command may be issued. `available_l`, if not
// null, receives the litres still allowed today.
LedgerGate ledger_gate(const IrrigationLedger *l, float max_daily_l,
                       uint32_t now_s, float *available_l);

// ── Command / feedback ──────────────────────────────────────────────────
// Record that a command was sent. Returns false (and changes nothing) if one is
// already in flight or the arguments are invalid.
bool ledger_issue(IrrigationLedger *l, const char *id, float volume_l,
                  uint32_t now_s, uint32_t timeout_s);

// Take back a command that was recorded but never left the building (e.g. the
// radio queue was full). Clears the in-flight slot and undoes the issue count.
// No-op when nothing is in flight.
void ledger_cancel(IrrigationLedger *l);

// The radio gave up (no ACK after all retries) on the in-flight command `id`:
// release the slot now instead of waiting for the loss timeout, but do NOT mark
// the id as settled - if Node C did run it after all, its late feedback must
// still be counted. Counts as a timeout. Returns false (no change) if `id` is
// not the in-flight command.
bool ledger_abandon(IrrigationLedger *l, const char *id);

LedgerFeedback ledger_feedback(IrrigationLedger *l, const char *id, float delivered_l);

// Call periodically. Returns true when the in-flight command was just declared lost.
bool ledger_tick(IrrigationLedger *l, uint32_t now_s);

void ledger_start_cooldown(IrrigationLedger *l, uint32_t now_s, uint32_t seconds);
