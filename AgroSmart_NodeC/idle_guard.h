#pragma once

#include <stdint.h>

// ═══════════════════════════════════════════════════════════════════════════
// idle_guard - detects a pump that will not switch off and a valve that will not close.
//
// While a cycle runs, actuators.cpp watches current and flow. This module watches the OTHER state:
// the controller has commanded everything OFF, so there must be no motor current and no water
// flow. Two things can break that, and neither is visible to the cycle logic:
//
//   PUMP_ON  A relay contact welded shut (the inductive arc of a 12 V pump melts the contacts), so
//            the pump keeps running after the relay is released. Seen as motor current while idle.
//   FLOW     A valve stuck open or leaking, or a burst line: water pulses on the flow meter while
//            idle. (Residual flow right after a cycle is normal, so a settle time is ignored.)
//
// Both are reported to Node B in the heartbeat as a hardware fault, which blocks automatic irrigation.
// PUMP_ON stays latched until the node is power-cycled (a welded relay needs a person). FLOW clears
// itself after a long quiet spell so a transient does not block irrigation for good.
//
// Pure logic (no Arduino includes) so it is unit-tested on a PC against simulated noisy sensors.
// ═══════════════════════════════════════════════════════════════════════════

#define IDLE_FAULT_PUMP_ON 0x01
#define IDLE_FAULT_FLOW    0x02

struct IdleGuardConfig {
    float    pump_current_a;      // motor current above this while idle counts as "pump on"
    uint8_t  pump_samples;        // ... for this many consecutive samples
    uint32_t pump_settle_ms;      // ignore current this long after a cycle ends (relay + spin-down)
    uint32_t flow_settle_ms;      // ignore flow this long after a cycle ends (line draining)
    uint32_t flow_window_ms;      // flow is judged per window of this length
    uint32_t flow_pulses;         // a window with at least this many pulses is a "flowing" window
    uint8_t  flow_windows;        // consecutive flowing windows that raise the fault
    uint32_t flow_clear_ms;       // quiet time (no flowing window) that clears a latched FLOW fault
};

struct IdleGuard {
    IdleGuardConfig cfg;
    uint8_t  faults;
    uint32_t settle_started_ms;
    // pump
    uint8_t  pump_hits;
    // flow
    uint32_t window_started_ms;
    uint32_t window_start_pulses;
    uint8_t  window_open;
    uint8_t  flow_hits;
    uint32_t quiet_ms;
};

// Start guarding (the controller has just booted with everything off).
void idle_guard_init(IdleGuard *g, const IdleGuardConfig *cfg, uint32_t now_ms, uint32_t pulse_count);

// A pump cycle has just ended: restart the settle timers and the flow window.
void idle_guard_cycle_ended(IdleGuard *g, uint32_t now_ms, uint32_t pulse_count);

// Call about once per second while the actuator is idle. `pulse_count` is the free-running
// flow-meter pulse counter (wrap-safe); `current_a` is the measured motor current.
void idle_guard_sample(IdleGuard *g, uint32_t now_ms, float current_a, uint32_t pulse_count);

// Bit mask of IDLE_FAULT_* currently active (0 = healthy).
uint8_t idle_guard_faults(const IdleGuard *g);
