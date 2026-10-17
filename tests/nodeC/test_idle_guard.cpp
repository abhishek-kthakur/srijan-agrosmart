// Host test for AgroSmart_NodeC/idle_guard.cpp
#include <stdint.h>
#include "mini_test.h"
#include "idle_guard.h"

// The shipped defaults (AgroSmart_NodeC/config.h): 1.0 A for 5 samples, 3 s / 30 s settle, 10 s
// windows of 45 pulses (0.1 L at 450 pulses/L), 3 windows, 10 min to clear.
static IdleGuardConfig cfg()
{
    IdleGuardConfig c;
    c.pump_current_a = 1.0f;
    c.pump_samples = 5;
    c.pump_settle_ms = 3000;
    c.flow_settle_ms = 30000;
    c.flow_window_ms = 10000;
    c.flow_pulses = 45;
    c.flow_windows = 3;
    c.flow_clear_ms = 600000;
    return c;
}

static uint32_t g_rng = 99;
static uint32_t rnd()
{
    g_rng = g_rng * 1664525u + 1013904223u;
    return g_rng >> 8;
}

// Drive the guard once per second for `seconds`, with a function giving current and cumulative pulses.
struct Plant {
    uint32_t t_ms = 0;
    uint32_t pulses = 0;
};

static void run(IdleGuard &g, Plant &p, int seconds, float current_a, float pulses_per_s)
{
    float carry = 0;
    for (int i = 0; i < seconds; i++) {
        p.t_ms += 1000;
        carry += pulses_per_s;
        uint32_t whole = (uint32_t)carry;
        p.pulses += whole;
        carry -= whole;
        idle_guard_sample(&g, p.t_ms, current_a, p.pulses);
    }
}

TEST(a_quiet_noisy_idle_system_never_faults_over_three_hours)
{
    IdleGuardConfig c = cfg();
    IdleGuard g;
    Plant p;
    idle_guard_init(&g, &c, 0, 0);
    for (int i = 0; i < 3 * 3600; i++) {
        p.t_ms += 1000;
        float current = ((int)(rnd() % 600) - 300) / 1000.0f;      // +/-0.3 A of sensor noise
        if (rnd() % 400 == 0) p.pulses += 1 + rnd() % 4;            // an occasional stray pulse (EMI)
        idle_guard_sample(&g, p.t_ms, current, p.pulses);
    }
    CHECK_EQ(idle_guard_faults(&g), 0);
}

TEST(a_welded_relay_raises_the_pump_fault_after_exactly_five_seconds_and_latches)
{
    IdleGuardConfig c = cfg();
    IdleGuard g;
    Plant p;
    idle_guard_init(&g, &c, 0, 0);
    run(g, p, 10, 0.0f, 0);                                         // healthy start
    run(g, p, 4, 3.0f, 0);                                          // pump current 3 A: four samples...
    CHECK_EQ(idle_guard_faults(&g), 0);
    run(g, p, 1, 3.0f, 0);                                          // ...the fifth trips it
    CHECK(idle_guard_faults(&g) & IDLE_FAULT_PUMP_ON);
    run(g, p, 3600, 0.0f, 0);                                       // even if the current later drops, it stays
    CHECK(idle_guard_faults(&g) & IDLE_FAULT_PUMP_ON);
}

TEST(a_short_current_spike_or_a_broken_streak_is_not_a_weld)
{
    IdleGuardConfig c = cfg();
    IdleGuard g;
    Plant p;
    idle_guard_init(&g, &c, 0, 0);
    run(g, p, 10, 0.0f, 0);
    for (int rep = 0; rep < 50; rep++) {
        run(g, p, 4, 2.5f, 0);                                      // four high samples ...
        run(g, p, 1, 0.1f, 0);                                      // ... then one clean one resets the streak
    }
    CHECK_EQ(idle_guard_faults(&g), 0);
}

TEST(current_right_after_a_cycle_is_ignored_while_the_pump_spins_down)
{
    IdleGuardConfig c = cfg();
    IdleGuard g;
    Plant p;
    idle_guard_init(&g, &c, 0, 0);
    run(g, p, 100, 0.0f, 0);
    idle_guard_cycle_ended(&g, p.t_ms, p.pulses);
    run(g, p, 2, 4.0f, 0);                                          // still spinning down inside the 3 s settle
    CHECK_EQ(idle_guard_faults(&g), 0);
    run(g, p, 12, 0.0f, 0);
    CHECK_EQ(idle_guard_faults(&g), 0);
}

TEST(current_that_persists_after_the_settle_is_a_fault)
{
    IdleGuardConfig c = cfg();
    IdleGuard g;
    Plant p;
    idle_guard_init(&g, &c, 0, 0);
    idle_guard_cycle_ended(&g, p.t_ms, p.pulses);
    run(g, p, 3 + 5, 4.0f, 0);                                      // 3 s settle, then five samples
    CHECK(idle_guard_faults(&g) & IDLE_FAULT_PUMP_ON);
}

TEST(a_leaking_valve_raises_the_flow_fault_after_three_flowing_windows)
{
    IdleGuardConfig c = cfg();
    IdleGuard g;
    Plant p;
    idle_guard_init(&g, &c, 0, 0);
    run(g, p, 40, 0.0f, 0);                                         // past the 30 s settle
    run(g, p, 25, 0.0f, 6.0f);                                      // 6 pulses/s = 60 per 10 s window (0.13 L)
    CHECK_EQ(idle_guard_faults(&g), 0);                             // two windows are not enough
    run(g, p, 15, 0.0f, 6.0f);
    CHECK(idle_guard_faults(&g) & IDLE_FAULT_FLOW);
    CHECK(!(idle_guard_faults(&g) & IDLE_FAULT_PUMP_ON));           // independent bits
}

TEST(residual_flow_during_the_settle_after_a_cycle_is_ignored)
{
    IdleGuardConfig c = cfg();
    IdleGuard g;
    Plant p;
    idle_guard_init(&g, &c, 0, 0);
    run(g, p, 100, 0.0f, 0);
    idle_guard_cycle_ended(&g, p.t_ms, p.pulses);
    run(g, p, 29, 0.0f, 20.0f);                                     // the line drains for 29 s
    CHECK_EQ(idle_guard_faults(&g), 0);
    run(g, p, 600, 0.0f, 0);                                        // then silence
    CHECK_EQ(idle_guard_faults(&g), 0);
}

TEST(a_drip_below_the_threshold_never_faults)
{
    IdleGuardConfig c = cfg();
    IdleGuard g;
    Plant p;
    idle_guard_init(&g, &c, 0, 0);
    run(g, p, 3600, 0.0f, 4.0f);                                    // 40 pulses per window: under 45
    CHECK_EQ(idle_guard_faults(&g), 0);
}

TEST(a_flowing_window_that_is_not_repeated_resets_the_count)
{
    IdleGuardConfig c = cfg();
    IdleGuard g;
    Plant p;
    idle_guard_init(&g, &c, 0, 0);
    run(g, p, 40, 0.0f, 0);
    for (int rep = 0; rep < 30; rep++) {
        run(g, p, 20, 0.0f, 6.0f);                                  // two flowing windows ...
        run(g, p, 10, 0.0f, 0.0f);                                  // ... then a quiet one
    }
    CHECK_EQ(idle_guard_faults(&g), 0);
}

TEST(a_flow_fault_clears_itself_after_ten_quiet_minutes_but_a_pump_fault_does_not)
{
    IdleGuardConfig c = cfg();
    IdleGuard g;
    Plant p;
    idle_guard_init(&g, &c, 0, 0);
    run(g, p, 40, 0.0f, 0);
    run(g, p, 40, 5.0f, 6.0f);                                      // both faults raised
    CHECK_EQ(idle_guard_faults(&g), IDLE_FAULT_PUMP_ON | IDLE_FAULT_FLOW);
    run(g, p, 500, 0.0f, 0);                                        // 8 minutes quiet: not yet
    CHECK(idle_guard_faults(&g) & IDLE_FAULT_FLOW);
    run(g, p, 150, 0.0f, 0);                                        // past 10 minutes
    CHECK(!(idle_guard_faults(&g) & IDLE_FAULT_FLOW));
    CHECK(idle_guard_faults(&g) & IDLE_FAULT_PUMP_ON);              // the weld needs a person
}

TEST(a_noisy_window_restarts_the_clear_timer)
{
    IdleGuardConfig c = cfg();
    IdleGuard g;
    Plant p;
    idle_guard_init(&g, &c, 0, 0);
    run(g, p, 40, 0.0f, 0);
    run(g, p, 40, 0.0f, 6.0f);
    CHECK(idle_guard_faults(&g) & IDLE_FAULT_FLOW);
    run(g, p, 500, 0.0f, 0);
    run(g, p, 12, 0.0f, 6.0f);                                      // flow returns just before the timer expires
    run(g, p, 500, 0.0f, 0);
    CHECK(idle_guard_faults(&g) & IDLE_FAULT_FLOW);                 // still latched: the quiet time restarted
    run(g, p, 200, 0.0f, 0);
    CHECK(!(idle_guard_faults(&g) & IDLE_FAULT_FLOW));
}

TEST(the_pulse_counter_wraparound_is_handled)
{
    IdleGuardConfig c = cfg();
    IdleGuard g;
    Plant p;
    p.pulses = 0xFFFFFF00u;                                         // about to wrap
    idle_guard_init(&g, &c, 0, p.pulses);
    run(g, p, 40, 0.0f, 0);
    CHECK_EQ(idle_guard_faults(&g), 0);
    run(g, p, 40, 0.0f, 6.0f);                                      // flow carries the counter through zero
    CHECK(idle_guard_faults(&g) & IDLE_FAULT_FLOW);
}

TEST(millis_wraparound_is_handled)
{
    IdleGuardConfig c = cfg();
    IdleGuard g;
    Plant p;
    p.t_ms = 0xFFFFFFFFu - 20000u;                                  // wraps 20 s into the run
    idle_guard_init(&g, &c, p.t_ms, 0);
    run(g, p, 60, 0.0f, 0);
    CHECK_EQ(idle_guard_faults(&g), 0);
    run(g, p, 8, 3.0f, 0);
    CHECK(idle_guard_faults(&g) & IDLE_FAULT_PUMP_ON);
}

int main()
{
    RUN(a_quiet_noisy_idle_system_never_faults_over_three_hours);
    RUN(a_welded_relay_raises_the_pump_fault_after_exactly_five_seconds_and_latches);
    RUN(a_short_current_spike_or_a_broken_streak_is_not_a_weld);
    RUN(current_right_after_a_cycle_is_ignored_while_the_pump_spins_down);
    RUN(current_that_persists_after_the_settle_is_a_fault);
    RUN(a_leaking_valve_raises_the_flow_fault_after_three_flowing_windows);
    RUN(residual_flow_during_the_settle_after_a_cycle_is_ignored);
    RUN(a_drip_below_the_threshold_never_faults);
    RUN(a_flowing_window_that_is_not_repeated_resets_the_count);
    RUN(a_flow_fault_clears_itself_after_ten_quiet_minutes_but_a_pump_fault_does_not);
    RUN(a_noisy_window_restarts_the_clear_timer);
    RUN(the_pulse_counter_wraparound_is_handled);
    RUN(millis_wraparound_is_handled);
    return TEST_SUMMARY();
}
