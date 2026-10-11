#pragma once

#include <stdint.h>

// ═══════════════════════════════════════════════════════════════════════════
// manual_stop - "sticky" operator stop for automatic irrigation.
//
// An emergency stop from the HMI used to halt the pump once and nothing more:
// the next decision cycle (a minute later) would start irrigating again. This
// latch keeps automatic irrigation blocked for a hold period after an ESTOP,
// until it expires or the operator starts a manual irrigation (which releases it).
//
// One 32-bit word, written by uart_task and read by decision_task. A 32-bit
// aligned access is atomic on the ESP32, so no mutex is needed. Times are
// millis(); comparisons are wrap-safe (49-day rollover).
// ═══════════════════════════════════════════════════════════════════════════

void manualStopEngage(uint32_t now_ms, uint32_t hold_ms);   // (re)start the hold
void manualStopRelease();                                    // operator override: allow auto again
bool manualStopActive(uint32_t now_ms);                      // true while auto irrigation must stay blocked
