#pragma once

#include <stdint.h>

// ═══════════════════════════════════════════════════════════════════════════
// Stuck-sensor detection for the 7-in-1 soil probe.
//
// A probe that has hung or lost its sensing element often keeps answering
// Modbus with the same register values forever, which passes CRC and range
// checks. If ALL seven values are bit-identical for `threshold` consecutive
// readings the data is treated as stale. Pure logic (no hardware) so it is
// unit-tested on a PC.
// ═══════════════════════════════════════════════════════════════════════════

#define SOIL_VALUE_COUNT 7

struct SoilStaleState {
    float    last[SOIL_VALUE_COUNT];
    uint16_t identicalCount;   // consecutive readings equal to `last` (excluding the first)
    bool     haveLast;
};

void soilStaleInit(SoilStaleState *s);

// Feed one reading (vwc, soil_temp, ec, ph, N, P, K). Returns true when the
// reading is considered stale (identical `threshold` times in a row).
// NaN in any value resets the detector (a failed read is not "stuck").
bool soilStaleUpdate(SoilStaleState *s, const float values[SOIL_VALUE_COUNT],
                     uint16_t threshold);
