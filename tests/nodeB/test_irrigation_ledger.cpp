// Host test for AgroSmart_NodeB/irrigation_ledger.cpp
#include <math.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <string>
#include "mini_test.h"
#include "irrigation_ledger.h"

static const float MAX_DAILY    = 6000.0f;
static const uint32_t TIMEOUT_S = 3000;

static IrrigationLedger fresh()
{
    IrrigationLedger l;
    ledger_init(&l);
    return l;
}

TEST(new_ledger_is_open_with_zero_total)
{
    IrrigationLedger l = fresh();
    float avail        = -1;
    CHECK(ledger_gate(&l, MAX_DAILY, 100, &avail) == LEDGER_GATE_OPEN);
    CHECK_NEAR(avail, MAX_DAILY, 1e-3);
    CHECK_NEAR(l.daily_total_l, 0.0, 1e-6);
    CHECK(ledger_valid(&l) == false);  // not sealed yet -> checksum is 0
    ledger_seal(&l);
    CHECK(ledger_valid(&l));
}

TEST(issue_blocks_further_commands_until_feedback)
{
    IrrigationLedger l = fresh();
    CHECK(ledger_issue(&l, "CMD_A", 180.0f, 10, TIMEOUT_S));
    CHECK(ledger_gate(&l, MAX_DAILY, 11, NULL) == LEDGER_GATE_IN_FLIGHT);
    CHECK(!ledger_issue(&l, "CMD_B", 50.0f, 12, TIMEOUT_S));  // refused: one at a time
    CHECK_EQ(l.n_issued, 1);
    CHECK(strcmp(l.flight_id, "CMD_A") == 0);
}

TEST(matched_feedback_counts_delivered_and_clears_flight)
{
    IrrigationLedger l = fresh();
    ledger_issue(&l, "CMD_A", 180.0f, 10, TIMEOUT_S);
    CHECK(ledger_feedback(&l, "CMD_A", 175.5f) == LEDGER_FB_MATCHED);
    CHECK_NEAR(l.daily_total_l, 175.5, 1e-3);
    CHECK(!l.in_flight);
    CHECK(ledger_gate(&l, MAX_DAILY, 20, NULL) == LEDGER_GATE_OPEN);
}

TEST(partial_delivery_leaves_no_phantom_pending_volume)
{
    // THE old bug: commanded 2000 L, pump delivered 180 L (time limit). The old
    // code kept 1820 L "pending" forever; three such cycles locked irrigation out.
    IrrigationLedger l = fresh();
    for (int cycle = 0; cycle < 50; cycle++) {
        char id[LEDGER_ID_LEN];
        snprintf(id, sizeof(id), "CMD_%d", cycle);
        l.daily_total_l = 0.0f;  // new day each cycle
        CHECK(ledger_issue(&l, id, 2000.0f, 1000u * cycle, TIMEOUT_S));
        CHECK(ledger_feedback(&l, id, 180.0f) == LEDGER_FB_MATCHED);
        float avail = 0;
        CHECK(ledger_gate(&l, MAX_DAILY, 1000u * cycle + 1, &avail) == LEDGER_GATE_OPEN);
        CHECK_NEAR(avail, MAX_DAILY - 180.0, 1e-3);  // only 180 L used, not 2000
    }
}

TEST(duplicate_feedback_is_not_double_counted)
{
    IrrigationLedger l = fresh();
    ledger_issue(&l, "CMD_A", 100.0f, 0, TIMEOUT_S);
    CHECK(ledger_feedback(&l, "CMD_A", 100.0f) == LEDGER_FB_MATCHED);
    CHECK(ledger_feedback(&l, "CMD_A", 100.0f) == LEDGER_FB_DUPLICATE);
    CHECK(ledger_feedback(&l, "CMD_A", 100.0f) == LEDGER_FB_DUPLICATE);
    CHECK_NEAR(l.daily_total_l, 100.0, 1e-3);
    CHECK_EQ(l.n_duplicate, 2);
}

TEST(unmatched_feedback_counts_water_but_keeps_flight)
{
    IrrigationLedger l = fresh();
    ledger_issue(&l, "CMD_AUTO", 180.0f, 0, TIMEOUT_S);
    // A manual dose from the Pico completes while the automatic command is in flight.
    CHECK(ledger_feedback(&l, "CMD_MANUAL_1", 40.0f) == LEDGER_FB_UNMATCHED);
    CHECK_NEAR(l.daily_total_l, 40.0, 1e-3);
    CHECK(l.in_flight);
    CHECK(strcmp(l.flight_id, "CMD_AUTO") == 0);
}

TEST(busy_rejection_for_another_command_changes_nothing)
{
    IrrigationLedger l = fresh();
    ledger_issue(&l, "CMD_AUTO", 180.0f, 0, TIMEOUT_S);
    // Node C answers a different command with a zero-volume "busy" feedback.
    CHECK(ledger_feedback(&l, "CMD_OTHER", 0.0f) == LEDGER_FB_UNMATCHED);
    CHECK_NEAR(l.daily_total_l, 0.0, 1e-6);
    CHECK(l.in_flight);  // the real run is NOT cleared
}

TEST(lost_command_times_out_and_late_feedback_is_still_counted)
{
    IrrigationLedger l = fresh();
    ledger_issue(&l, "CMD_A", 180.0f, 100, TIMEOUT_S);
    CHECK(!ledger_tick(&l, 100 + TIMEOUT_S - 1));  // not yet
    CHECK(l.in_flight);
    CHECK(ledger_tick(&l, 100 + TIMEOUT_S));  // deadline reached
    CHECK(!l.in_flight);
    CHECK_EQ(l.n_timeout, 1);
    CHECK(ledger_gate(&l, MAX_DAILY, 100 + TIMEOUT_S, NULL) == LEDGER_GATE_OPEN);
    // The pump had in fact run; its feedback shows up much later.
    CHECK(ledger_feedback(&l, "CMD_A", 150.0f) == LEDGER_FB_UNMATCHED);
    CHECK_NEAR(l.daily_total_l, 150.0, 1e-3);
}

TEST(day_rollover_resets_total_but_not_flight)
{
    IrrigationLedger l = fresh();
    ledger_roll_day(&l, 20000);
    l.daily_total_l = 4000.0f;
    ledger_issue(&l, "CMD_A", 100.0f, 0, TIMEOUT_S);
    ledger_roll_day(&l, 20000);  // same day: nothing happens
    CHECK_NEAR(l.daily_total_l, 4000.0, 1e-3);
    ledger_roll_day(&l, 20001);  // next day
    CHECK_NEAR(l.daily_total_l, 0.0, 1e-6);
    CHECK(l.in_flight);
    CHECK_EQ(l.day_number, 20001);
}

TEST(unknown_wall_clock_never_resets_or_initialises_the_day)
{
    IrrigationLedger l = fresh();
    l.daily_total_l    = 500.0f;
    ledger_roll_day(&l, 0);
    CHECK_NEAR(l.daily_total_l, 500.0, 1e-3);
    CHECK_EQ(l.day_number, 0);
    ledger_roll_day(&l, 20000);  // first real day adopts, keeps the total
    CHECK_NEAR(l.daily_total_l, 500.0, 1e-3);
    CHECK_EQ(l.day_number, 20000);
}

TEST(daily_limit_gate)
{
    IrrigationLedger l = fresh();
    l.daily_total_l    = MAX_DAILY - 10.0f;
    float avail        = 0;
    CHECK(ledger_gate(&l, MAX_DAILY, 0, &avail) == LEDGER_GATE_OPEN);
    CHECK_NEAR(avail, 10.0, 1e-3);
    l.daily_total_l = MAX_DAILY;
    CHECK(ledger_gate(&l, MAX_DAILY, 0, &avail) == LEDGER_GATE_DAILY_LIMIT);
    CHECK_NEAR(avail, 0.0, 1e-6);
    l.daily_total_l = MAX_DAILY + 500.0f;  // overshoot never reports negative room
    ledger_gate(&l, MAX_DAILY, 0, &avail);
    CHECK_NEAR(avail, 0.0, 1e-6);
}

TEST(cooldown_blocks_then_expires)
{
    IrrigationLedger l = fresh();
    ledger_start_cooldown(&l, 1000, 1800);
    CHECK(ledger_gate(&l, MAX_DAILY, 1001, NULL) == LEDGER_GATE_COOLDOWN);
    CHECK(ledger_gate(&l, MAX_DAILY, 2799, NULL) == LEDGER_GATE_COOLDOWN);
    CHECK(ledger_gate(&l, MAX_DAILY, 2800, NULL) == LEDGER_GATE_OPEN);
}

TEST(cooldown_is_wraparound_safe)
{
    IrrigationLedger l = fresh();
    uint32_t now       = 0xFFFFFF00u;     // uptime counter about to wrap
    ledger_start_cooldown(&l, now, 600);  // expires after the wrap
    CHECK(ledger_gate(&l, MAX_DAILY, now + 100, NULL) == LEDGER_GATE_COOLDOWN);
    CHECK(ledger_gate(&l, MAX_DAILY, now + 600, NULL) == LEDGER_GATE_OPEN);
}

TEST(in_flight_takes_priority_over_cooldown_and_limit)
{
    IrrigationLedger l = fresh();
    ledger_issue(&l, "CMD_A", 10.0f, 0, TIMEOUT_S);
    ledger_start_cooldown(&l, 0, 1000);
    l.daily_total_l = MAX_DAILY;
    CHECK(ledger_gate(&l, MAX_DAILY, 1, NULL) == LEDGER_GATE_IN_FLIGHT);
}

TEST(corrupt_delivered_values_count_nothing)
{
    IrrigationLedger l = fresh();
    ledger_issue(&l, "CMD_A", 100.0f, 0, TIMEOUT_S);
    CHECK(ledger_feedback(&l, "CMD_A", NAN) == LEDGER_FB_MATCHED);
    CHECK_NEAR(l.daily_total_l, 0.0, 1e-6);
    CHECK(ledger_feedback(&l, "CMD_B", -50.0f) == LEDGER_FB_UNMATCHED);
    CHECK(ledger_feedback(&l, "CMD_C", 1e9f) == LEDGER_FB_UNMATCHED);
    CHECK_NEAR(l.daily_total_l, 0.0, 1e-6);
}

TEST(invalid_issue_arguments_are_rejected)
{
    IrrigationLedger l = fresh();
    CHECK(!ledger_issue(&l, NULL, 10.0f, 0, TIMEOUT_S));
    CHECK(!ledger_issue(&l, "", 10.0f, 0, TIMEOUT_S));
    CHECK(!ledger_issue(&l, "CMD_A", 0.0f, 0, TIMEOUT_S));
    CHECK(!ledger_issue(&l, "CMD_A", -5.0f, 0, TIMEOUT_S));
    CHECK(!ledger_issue(&l, "CMD_A", NAN, 0, TIMEOUT_S));
    CHECK(!l.in_flight);
    CHECK_EQ(l.n_issued, 0);
}

TEST(long_ids_are_truncated_safely)
{
    IrrigationLedger l = fresh();
    std::string longId(100, 'Z');
    CHECK(ledger_issue(&l, longId.c_str(), 10.0f, 0, TIMEOUT_S));
    CHECK(strlen(l.flight_id) == LEDGER_ID_LEN - 1);
    CHECK(ledger_feedback(&l, longId.c_str(), 10.0f) == LEDGER_FB_MATCHED);
}

TEST(cancel_rolls_back_an_issue_that_never_left_the_building)
{
    // decision_task records the command, then tries to queue it for the radio.
    // If the queue is full the command must be taken back without side effects.
    IrrigationLedger l = fresh();
    l.daily_total_l    = 100.0f;
    CHECK(ledger_issue(&l, "CMD_A", 180.0f, 10, TIMEOUT_S));
    CHECK_EQ(l.n_issued, 1);
    ledger_cancel(&l);
    CHECK(!l.in_flight);
    CHECK_EQ(l.n_issued, 0);
    CHECK_NEAR(l.daily_total_l, 100.0, 1e-3);
    CHECK(strlen(l.flight_id) == 0);
    CHECK(ledger_gate(&l, MAX_DAILY, 11, NULL) == LEDGER_GATE_OPEN);
    // and it is harmless when nothing is in flight
    ledger_cancel(&l);
    CHECK_EQ(l.n_issued, 0);
    // a fresh command can be issued afterwards
    CHECK(ledger_issue(&l, "CMD_B", 50.0f, 12, TIMEOUT_S));
}

TEST(abandon_frees_the_slot_but_late_feedback_still_counts)
{
    IrrigationLedger l = fresh();
    CHECK(ledger_issue(&l, "CMD_A", 60.0f, 10, TIMEOUT_S));
    CHECK(!ledger_abandon(&l, "CMD_OTHER"));  // not the in-flight command: no change
    CHECK(l.in_flight);
    CHECK(ledger_abandon(&l, "CMD_A"));
    CHECK(!l.in_flight);
    CHECK_EQ(l.n_timeout, 1);
    CHECK(!ledger_abandon(&l, "CMD_A"));  // nothing in flight any more
    // The radio never heard an ACK, but Node C ran the cycle: its feedback must be counted once.
    CHECK(ledger_feedback(&l, "CMD_A", 55.0f) == LEDGER_FB_UNMATCHED);
    CHECK_NEAR(l.daily_total_l, 55.0, 1e-3);
    CHECK(ledger_feedback(&l, "CMD_A", 55.0f) == LEDGER_FB_DUPLICATE);
    CHECK_NEAR(l.daily_total_l, 55.0, 1e-3);
}

TEST(persistence_roundtrip_and_corruption_detection)
{
    IrrigationLedger l = fresh();
    ledger_roll_day(&l, 20000);
    ledger_issue(&l, "CMD_A", 180.0f, 500, TIMEOUT_S);
    ledger_feedback(&l, "CMD_OLD", 12.0f);
    ledger_seal(&l);
    CHECK(ledger_valid(&l));

    IrrigationLedger copy;
    memcpy(&copy, &l, sizeof(copy));  // what NVS would hand back
    CHECK(ledger_valid(&copy));
    CHECK(copy.in_flight);
    CHECK(strcmp(copy.flight_id, "CMD_A") == 0);
    CHECK_NEAR(copy.daily_total_l, 12.0, 1e-3);

    // flip a single bit anywhere in the data -> must be rejected
    for (size_t i = 0; i < offsetof(IrrigationLedger, checksum); i++) {
        IrrigationLedger bad;
        memcpy(&bad, &l, sizeof(bad));
        ((uint8_t *)&bad)[i] ^= 0x01;
        CHECK(!ledger_valid(&bad));
    }
}

TEST(after_restore_restarts_deadline_and_clears_cooldown)
{
    IrrigationLedger l = fresh();
    ledger_issue(&l, "CMD_A", 180.0f, 90000, TIMEOUT_S);  // issued long before reboot
    ledger_start_cooldown(&l, 90000, 1800);
    ledger_after_restore(&l, 5, TIMEOUT_S);  // uptime restarted at ~0
    CHECK(l.in_flight);
    CHECK_EQ(l.flight_deadline_s, 5 + TIMEOUT_S);
    CHECK_EQ(l.cooldown_until_s, 0);
    CHECK(!ledger_tick(&l, 6));                                        // does not time out instantly
    CHECK(ledger_feedback(&l, "CMD_A", 100.0f) == LEDGER_FB_MATCHED);  // late feedback still matches
}

TEST(seen_ring_forgets_only_after_capacity_is_exceeded)
{
    IrrigationLedger l = fresh();
    for (int i = 0; i < LEDGER_SEEN_IDS; i++) {
        char id[LEDGER_ID_LEN];
        snprintf(id, sizeof(id), "OLD_%d", i);
        ledger_feedback(&l, id, 1.0f);
    }
    CHECK(ledger_feedback(&l, "OLD_0", 1.0f) == LEDGER_FB_DUPLICATE);  // still remembered
    ledger_feedback(&l, "NEW_1", 1.0f);                                // evicts OLD_0
    CHECK(ledger_feedback(&l, "OLD_0", 1.0f) == LEDGER_FB_UNMATCHED);  // documented limit
}

// ── Randomised model check ────────────────────────────────────────────────
// Drive the ledger with random sequences of issue / feedback / duplicate /
// manual / lost / timeout events and compare against an independent reference
// model. Invariants: the daily total equals the water delivered exactly once;
// at most one command is ever in flight; the total never goes negative.
struct Rng {
    uint32_t s;
    uint32_t next()
    {
        s = s * 1664525u + 1013904223u;
        return s >> 8;
    }
};

TEST(random_sequences_match_reference_model)
{
    for (uint32_t seed = 1; seed <= 300; seed++) {
        Rng rng{seed};
        IrrigationLedger l         = fresh();
        double expected            = 0.0;
        uint32_t now               = 1000;
        int next_id                = 0;
        char flight[LEDGER_ID_LEN] = "";
        bool model_flight          = false;
        uint32_t deadline          = 0;
        std::string settled[LEDGER_SEEN_IDS];
        int settled_n = 0;
        auto settle   = [&](const char *id) {
            settled[settled_n % LEDGER_SEEN_IDS] = id;
            settled_n++;
        };

        for (int step = 0; step < 200; step++) {
            now += 1 + rng.next() % 400;
            switch (rng.next() % 6) {
                case 0: {  // issue
                    char id[LEDGER_ID_LEN];
                    snprintf(id, sizeof(id), "C%d", next_id++);
                    bool ok = ledger_issue(&l, id, 100.0f, now, TIMEOUT_S);
                    CHECK(ok == !model_flight);
                    if (ok) {
                        model_flight = true;
                        strcpy(flight, id);
                        deadline = now + TIMEOUT_S;
                    }
                    break;
                }
                case 1: {  // matching feedback
                    if (!model_flight) break;
                    float d = (float)(rng.next() % 200);
                    CHECK(ledger_feedback(&l, flight, d) == LEDGER_FB_MATCHED);
                    expected += d;
                    settle(flight);
                    model_flight = false;
                    break;
                }
                case 2: {  // duplicate of something already settled
                    if (settled_n == 0) break;
                    const std::string &s =
                        settled[rng.next() % (settled_n < LEDGER_SEEN_IDS ? settled_n : LEDGER_SEEN_IDS)];
                    CHECK(ledger_feedback(&l, s.c_str(), 77.0f) == LEDGER_FB_DUPLICATE);
                    break;
                }
                case 3: {  // manual / unknown command
                    char id[LEDGER_ID_LEN];
                    snprintf(id, sizeof(id), "M%d", next_id++);
                    float d = (float)(rng.next() % 50);
                    CHECK(ledger_feedback(&l, id, d) == LEDGER_FB_UNMATCHED);
                    expected += d;
                    settle(id);
                    break;
                }
                case 4: {  // time passes -> maybe timeout
                    bool t        = ledger_tick(&l, now);
                    bool expect_t = model_flight && (int32_t)(now - deadline) >= 0;
                    CHECK(t == expect_t);
                    if (expect_t) model_flight = false;
                    break;
                }
                default: {  // late feedback for a command we gave up on
                    char id[LEDGER_ID_LEN];
                    snprintf(id, sizeof(id), "L%d", next_id++);
                    float d = (float)(rng.next() % 30);
                    CHECK(ledger_feedback(&l, id, d) == LEDGER_FB_UNMATCHED);
                    expected += d;
                    settle(id);
                    break;
                }
            }
            CHECK_NEAR(l.daily_total_l, expected, 0.01);
            CHECK(l.daily_total_l >= 0.0f);
            CHECK((l.in_flight != 0) == model_flight);
        }
    }
}

int main()
{
    RUN(new_ledger_is_open_with_zero_total);
    RUN(issue_blocks_further_commands_until_feedback);
    RUN(matched_feedback_counts_delivered_and_clears_flight);
    RUN(partial_delivery_leaves_no_phantom_pending_volume);
    RUN(duplicate_feedback_is_not_double_counted);
    RUN(unmatched_feedback_counts_water_but_keeps_flight);
    RUN(busy_rejection_for_another_command_changes_nothing);
    RUN(lost_command_times_out_and_late_feedback_is_still_counted);
    RUN(day_rollover_resets_total_but_not_flight);
    RUN(unknown_wall_clock_never_resets_or_initialises_the_day);
    RUN(daily_limit_gate);
    RUN(cooldown_blocks_then_expires);
    RUN(cooldown_is_wraparound_safe);
    RUN(in_flight_takes_priority_over_cooldown_and_limit);
    RUN(corrupt_delivered_values_count_nothing);
    RUN(invalid_issue_arguments_are_rejected);
    RUN(long_ids_are_truncated_safely);
    RUN(cancel_rolls_back_an_issue_that_never_left_the_building);
    RUN(abandon_frees_the_slot_but_late_feedback_still_counts);
    RUN(persistence_roundtrip_and_corruption_detection);
    RUN(after_restore_restarts_deadline_and_clears_cooldown);
    RUN(seen_ring_forgets_only_after_capacity_is_exceeded);
    RUN(random_sequences_match_reference_model);
    return TEST_SUMMARY();
}
