#pragma once

#include <stdint.h>
#include "structs.h"
#include "irrigation_ledger.h"

// ═══════════════════════════════════════════════════════════════════════════
// decision_core - the irrigation decision rules of Node B.
//
// Pure logic (no Arduino / FreeRTOS includes), so every gate and every number of
// the FAO-56 soil-water balance is unit-tested on a PC (tests/nodeB/test_decision_core.cpp).
// decision_task gathers the inputs (sensor record, battery and actuator state, ledger,
// operator stop, radio state), calls these functions in order and acts on the result.
//
// A decision runs in four stages. The first gate that fails decides, with a reason code:
//
//   1. decision_safety_gate     sensor health flags, sensor ranges, Node C battery, Node C hardware
//   2. decision_water_balance   TAW, RAW, deficit (and VPD, informational) from the filtered VWC
//   3. decision_operational_gate operator STOP, rain lock, settle time, in-flight command,
//                                fault cool-down, daily limit, deficit threshold, command path
//   4. decision_dose_l          litres to order, capped by max dose, pump capacity and daily budget
//
// The VWC median filter runs only for records that passed stage 1, so a faulty reading
// never enters the filter window.
// ═══════════════════════════════════════════════════════════════════════════

// ── Decision engine limits ─────────────────────────────────────────────────
#define VWC_MEDIAN_WINDOW            5
#define ACTIVATION_MARGIN_MM         2.0f  // irrigate when deficit >= RAW + this margin
#define MIN_VALID_VWC_PERCENT        0.0f
#define MAX_VALID_VWC_PERCENT        100.0f
#define MIN_VALID_HUMIDITY_PERCENT   0.0f
#define MAX_VALID_HUMIDITY_PERCENT   100.0f
#define MIN_VALID_TEMP_C             -40.0f
#define MAX_VALID_TEMP_C             85.0f
#define MIN_VALID_MAD_PERCENT        0.0f
#define MAX_VALID_MAD_PERCENT        100.0f
#define MIN_VALID_EFFICIENCY_PERCENT 0.0f
#define MAX_VALID_EFFICIENCY_PERCENT 100.0f
#define SECONDS_PER_DAY              86400

// ── Validation ─────────────────────────────────────────────────────────────
// A farm profile the decision engine can work with (FC above WP, percentages in range,
// positive depth, area and volume limits).
bool decision_profile_valid(const FarmProfile *p);

// Every value the decision uses is a real number within its physical range. Humidity is
// optional (NaN on hardware without a humidity sensor); soil moisture, air temperature
// and pressure are not.
bool decision_sensor_ranges_ok(const MasterSensorRecord *r);

// ── Time ───────────────────────────────────────────────────────────────────
// Day number for the daily water budget. 0 = wall-clock time unknown (epoch 0).
uint32_t decision_day_number(uint32_t epoch, uint32_t rollover_offset_s);

// Epoch to use for this decision, in order of trust: the record's own GPS time, Node B's
// real-time clock, the last known epoch (stale, but better than 0).
uint32_t decision_select_epoch(const MasterSensorRecord *r, uint32_t rtc_epoch, uint32_t last_epoch);

// ── VWC median filter ──────────────────────────────────────────────────────
// Damps single-sample spikes. Returns the raw value until the window is full.
struct VwcMedianFilter {
    float buffer[VWC_MEDIAN_WINDOW];
    uint8_t index;
    uint8_t count;
};

void vwc_filter_init(VwcMedianFilter *f);
float vwc_filter_push(VwcMedianFilter *f, float value);

// ── Gates ──────────────────────────────────────────────────────────────────
struct DecisionGateResult {
    bool go;         // true: every gate passed, compute the dose
    uint8_t reason;  // DecisionReason (REASON_NONE when go)
    uint8_t status;  // IrrigationStatus to record when blocked
};

// Stage 1. GPS faults are informational only (location / time metadata) and never block.
DecisionGateResult decision_safety_gate(const MasterSensorRecord *r, bool node_c_battery_ok, bool node_c_hardware_ok);

// Stage 2. Fills taw_mm, raw_mm, deficit_mm and vpd_kpa of `d`. VPD is NaN without humidity.
void decision_water_balance(const FarmProfile *p, float filtered_vwc_percent, float air_temp_c, float humidity_percent,
                            IrrigationDecision *d);

struct DecisionGateInputs {
    bool manual_stop;                // operator STOP latch is active
    float rainfall_mm;               // rain over the rain window
    float filtered_vwc_percent;      // median-filtered soil moisture
    uint32_t now_epoch;              // 0 = unknown
    uint32_t last_irrigation_epoch;  // 0 = never watered (since boot)
    LedgerGate ledger_gate;          // from ledger_gate()
    bool command_path_ready;         // a fresh Node C freshness token is held
};

// Stage 3, using the TAW / RAW / deficit of stage 2 (`d`).
DecisionGateResult decision_operational_gate(const FarmProfile *p, const IrrigationDecision *d,
                                             const DecisionGateInputs *in);

// Stage 4. Litres to order: deficit / efficiency x field area, capped by the profile's
// max dose, what the pump can deliver within its runtime limit, and today's remaining budget.
// 0 when nothing may be ordered.
float decision_dose_l(const FarmProfile *p, float deficit_mm, float pump_capacity_l, float available_today_l);
