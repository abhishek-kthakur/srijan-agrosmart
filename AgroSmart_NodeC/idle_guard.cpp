#include "idle_guard.h"

// millis()-style "a has reached b", correct across the 49-day wrap.
static bool reached(uint32_t now, uint32_t target)
{
    return (int32_t)(now - target) >= 0;
}

static void restart_flow_window(IdleGuard *g)
{
    g->window_open = 0;
    g->flow_hits = 0;
}

void idle_guard_init(IdleGuard *g, const IdleGuardConfig *cfg, uint32_t now_ms, uint32_t pulse_count)
{
    g->cfg = *cfg;
    g->faults = 0;
    g->pump_hits = 0;
    g->quiet_ms = 0;
    g->settle_started_ms = now_ms;
    g->window_started_ms = now_ms;
    g->window_start_pulses = pulse_count;
    restart_flow_window(g);
}

void idle_guard_cycle_ended(IdleGuard *g, uint32_t now_ms, uint32_t pulse_count)
{
    g->settle_started_ms = now_ms;
    g->pump_hits = 0;
    g->window_started_ms = now_ms;
    g->window_start_pulses = pulse_count;
    restart_flow_window(g);
    // A latched FLOW fault stays until enough quiet time accumulates; a latched PUMP_ON stays until reboot.
}

void idle_guard_sample(IdleGuard *g, uint32_t now_ms, float current_a, uint32_t pulse_count)
{
    // ── motor current while commanded off ───────────────────────────────────
    if (reached(now_ms, g->settle_started_ms + g->cfg.pump_settle_ms)) {
        if (current_a > g->cfg.pump_current_a) {
            if (g->pump_hits < 255) g->pump_hits++;
            if (g->pump_hits >= g->cfg.pump_samples) g->faults |= IDLE_FAULT_PUMP_ON;   // latched
        } else {
            g->pump_hits = 0;                     // a single clean sample breaks a streak (noise, not a weld)
        }
    }

    // ── water flow while the valve is commanded closed ──────────────────────
    if (!reached(now_ms, g->settle_started_ms + g->cfg.flow_settle_ms)) return;

    if (!g->window_open) {                        // first sample after the settle: open a window
        g->window_open = 1;
        g->window_started_ms = now_ms;
        g->window_start_pulses = pulse_count;
        return;
    }
    if (!reached(now_ms, g->window_started_ms + g->cfg.flow_window_ms)) return;

    const uint32_t pulses = pulse_count - g->window_start_pulses;       // wrap-safe
    const uint32_t elapsed = now_ms - g->window_started_ms;
    if (pulses >= g->cfg.flow_pulses) {                                  // a flowing window
        g->quiet_ms = 0;
        if (g->flow_hits < 255) g->flow_hits++;
        if (g->flow_hits >= g->cfg.flow_windows) g->faults |= IDLE_FAULT_FLOW;
    } else {                                                             // a quiet window
        g->flow_hits = 0;
        g->quiet_ms += elapsed;
        if ((g->faults & IDLE_FAULT_FLOW) && g->quiet_ms >= g->cfg.flow_clear_ms) {
            g->faults &= (uint8_t)~IDLE_FAULT_FLOW;                      // transient: let irrigation resume
            g->quiet_ms = 0;
        }
    }
    g->window_started_ms = now_ms;                                       // next window starts now
    g->window_start_pulses = pulse_count;
}

uint8_t idle_guard_faults(const IdleGuard *g)
{
    return g->faults;
}
