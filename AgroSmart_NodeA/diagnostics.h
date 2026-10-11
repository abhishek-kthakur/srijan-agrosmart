#pragma once

#include <stdint.h>

// ═══════════════════════════════════════════════════════════════════════════
// diagnostics.h - boot-reason logging and an NVS-persisted reboot counter.
//
// A healthy field node resets almost exclusively from POWERON. Repeated
// brownout / watchdog / panic resets are the main early-warning signals for
// power or firmware problems, and without persistence every boot starts from a
// blank slate. Mirrors the module of the same name in Node C.
// ═══════════════════════════════════════════════════════════════════════════

// Call once, as early as possible in setup().
void initDiagnostics();

uint32_t getRebootCount();
uint8_t  getLastResetReasonCode();   // raw esp_reset_reason_t cast to uint8_t
