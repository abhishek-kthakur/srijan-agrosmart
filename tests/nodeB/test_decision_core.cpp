// Host test for AgroSmart_NodeB/decision_core.cpp: the irrigation decision rules.
#include <math.h>
#include <string.h>
#include "mini_test.h"
#include "decision_core.h"

// The production defaults of AgroSmart_NodeB.ino (README worked example).
static FarmProfile profile()
{
    FarmProfile p;
    memset(&p, 0, sizeof(p));
    p.field_area_m2         = 1200.0f;
    p.root_depth_m          = 0.4f;
    p.field_capacity_vwc    = 32.0f;
    p.wilting_point_vwc     = 14.0f;
    p.mad_percent           = 50.0f;
    p.irrigation_efficiency = 82.0f;
    p.max_daily_l           = 6000.0f;
    p.max_dose_l            = 2000.0f;
    p.rain_lock_mm          = 5.0f;
    p.stab_delay_min        = 90;
    p.default_zone_id       = 1;
    return p;
}

// A healthy record: no faults, all values in range, no humidity sensor (NaN, as on current hardware).
static MasterSensorRecord record(float vwc)
{
    MasterSensorRecord r;
    memset(&r, 0, sizeof(r));
    r.vwc_percent = vwc;
    r.air_temp    = 25.0f;
    r.humidity    = NAN;
    r.pressure    = 1008.0f;
    r.rainfall    = 0.0f;
    r.health_flag = HEALTH_OK;
    return r;
}

// Inputs with every operational gate open.
static DecisionGateInputs open_inputs(float filtered_vwc)
{
    DecisionGateInputs in;
    in.manual_stop           = false;
    in.rainfall_mm           = 0.0f;
    in.filtered_vwc_percent  = filtered_vwc;
    in.now_epoch             = 1780000000u;
    in.last_irrigation_epoch = 0;
    in.ledger_gate           = LEDGER_GATE_OPEN;
    in.command_path_ready    = true;
    return in;
}

static IrrigationDecision balance(float vwc)
{
    FarmProfile p = profile();
    IrrigationDecision d;
    memset(&d, 0, sizeof(d));
    decision_water_balance(&p, vwc, 25.0f, NAN, &d);
    return d;
}

static DecisionGateResult gate(const DecisionGateInputs &in, float vwc)
{
    FarmProfile p        = profile();
    IrrigationDecision d = balance(vwc);
    return decision_operational_gate(&p, &d, &in);
}

// ── Profile validation ─────────────────────────────────────────────────────

TEST(default_profile_is_valid)
{
    FarmProfile p = profile();
    CHECK(decision_profile_valid(&p));
}

TEST(invalid_profiles_are_rejected)
{
    FarmProfile p        = profile();
    p.field_capacity_vwc = p.wilting_point_vwc;  // no available water
    CHECK(!decision_profile_valid(&p));

    p = profile(), p.mad_percent = 101.0f;
    CHECK(!decision_profile_valid(&p));
    p = profile(), p.irrigation_efficiency = -1.0f;
    CHECK(!decision_profile_valid(&p));
    p = profile(), p.root_depth_m = 0.0f;
    CHECK(!decision_profile_valid(&p));
    p = profile(), p.field_area_m2 = 0.0f;
    CHECK(!decision_profile_valid(&p));
    p = profile(), p.max_dose_l = 0.0f;
    CHECK(!decision_profile_valid(&p));
    p = profile(), p.max_daily_l = 0.0f;
    CHECK(!decision_profile_valid(&p));
    p = profile(), p.wilting_point_vwc = -1.0f;
    CHECK(!decision_profile_valid(&p));
    p = profile(), p.field_capacity_vwc = 101.0f;
    CHECK(!decision_profile_valid(&p));
    p = profile(), p.rain_lock_mm = -1.0f;
    CHECK(!decision_profile_valid(&p));
}

TEST(zero_efficiency_is_rejected)
{
    // The dose is deficit / efficiency: 0 % would divide by zero and order the full max dose
    FarmProfile p           = profile();
    p.irrigation_efficiency = 0.0f;
    CHECK(!decision_profile_valid(&p));
    p.irrigation_efficiency = 0.1f;  // poor, but a real number
    CHECK(decision_profile_valid(&p));
    p.irrigation_efficiency = 100.0f;  // the upper bound is allowed
    CHECK(decision_profile_valid(&p));
}

TEST(nan_in_any_profile_field_is_rejected)
{
    FarmProfile p           = profile();
    p.irrigation_efficiency = NAN;
    CHECK(!decision_profile_valid(&p));
    p = profile(), p.field_capacity_vwc = NAN;
    CHECK(!decision_profile_valid(&p));
    p = profile(), p.wilting_point_vwc = NAN;
    CHECK(!decision_profile_valid(&p));
    p = profile(), p.mad_percent = NAN;
    CHECK(!decision_profile_valid(&p));
    p = profile(), p.root_depth_m = NAN;
    CHECK(!decision_profile_valid(&p));
    p = profile(), p.field_area_m2 = NAN;
    CHECK(!decision_profile_valid(&p));
    p = profile(), p.max_dose_l = NAN;
    CHECK(!decision_profile_valid(&p));
    p = profile(), p.max_daily_l = NAN;
    CHECK(!decision_profile_valid(&p));
    p = profile(), p.rain_lock_mm = NAN;
    CHECK(!decision_profile_valid(&p));
}

// ── Sensor ranges ──────────────────────────────────────────────────────────

TEST(healthy_record_without_humidity_is_in_range)
{
    MasterSensorRecord r = record(25.0f);
    CHECK(decision_sensor_ranges_ok(&r));
}

TEST(out_of_range_or_missing_values_are_rejected)
{
    MasterSensorRecord r = record(NAN);
    CHECK(!decision_sensor_ranges_ok(&r));  // NaN moisture would otherwise pass every bound
    r = record(100.5f);
    CHECK(!decision_sensor_ranges_ok(&r));
    r = record(-0.1f);
    CHECK(!decision_sensor_ranges_ok(&r));

    r = record(25.0f), r.humidity = 101.0f;
    CHECK(!decision_sensor_ranges_ok(&r));
    r = record(25.0f), r.humidity = 55.0f;
    CHECK(decision_sensor_ranges_ok(&r));

    r = record(25.0f), r.air_temp = NAN;  // BMP280 offline
    CHECK(!decision_sensor_ranges_ok(&r));
    r = record(25.0f), r.air_temp = 90.0f;
    CHECK(!decision_sensor_ranges_ok(&r));
    r = record(25.0f), r.pressure = NAN;
    CHECK(!decision_sensor_ranges_ok(&r));
}

// ── Time ───────────────────────────────────────────────────────────────────

TEST(day_number_and_rollover_offset)
{
    CHECK_EQ(decision_day_number(0, 0), 0);  // unknown time never starts a day
    CHECK_EQ(decision_day_number(86400u * 20000u, 0), 20000);
    CHECK_EQ(decision_day_number(86400u * 20000u - 1u, 0), 19999);
    // IST: local midnight is 18:30 UTC, so 18:30 UTC already belongs to the next day
    CHECK_EQ(decision_day_number(86400u * 20000u - 19800u, 19800u), 20000);
}

TEST(epoch_priority_gps_then_rtc_then_last_known)
{
    MasterSensorRecord r = record(25.0f);
    r.timestamp_valid    = 1;
    r.timestamp_epoch    = 1000;
    CHECK_EQ(decision_select_epoch(&r, 2000, 3000), 1000);  // GPS time wins
    r.timestamp_valid = 0;
    CHECK_EQ(decision_select_epoch(&r, 2000, 3000), 2000);  // then the RTC
    CHECK_EQ(decision_select_epoch(&r, 0, 3000), 3000);     // then the last known epoch
    CHECK_EQ(decision_select_epoch(&r, 0, 0), 0);
}

// ── Median filter ──────────────────────────────────────────────────────────

TEST(median_filter_warm_up_returns_raw_values)
{
    VwcMedianFilter f;
    vwc_filter_init(&f);
    CHECK_NEAR(vwc_filter_push(&f, 20.0f), 20.0f, 1e-6);
    CHECK_NEAR(vwc_filter_push(&f, 99.0f), 99.0f, 1e-6);  // no smoothing until the window is full
    CHECK_NEAR(vwc_filter_push(&f, 21.0f), 21.0f, 1e-6);
    CHECK_NEAR(vwc_filter_push(&f, 22.0f), 22.0f, 1e-6);
}

TEST(median_filter_rejects_a_single_spike)
{
    VwcMedianFilter f;
    vwc_filter_init(&f);
    const float in[] = {20.0f, 21.0f, 22.0f, 23.0f, 24.0f};
    float out        = 0.0f;
    for (float v : in) out = vwc_filter_push(&f, v);
    CHECK_NEAR(out, 22.0f, 1e-6);
    CHECK_NEAR(vwc_filter_push(&f, 95.0f), 23.0f, 1e-6);  // spike replaces 20: {21,22,23,24,95}
    CHECK_NEAR(vwc_filter_push(&f, 2.0f), 23.0f, 1e-6);   // and a drop: {2,22,23,24,95}
}

// ── Stage 1: safety gate ───────────────────────────────────────────────────

TEST(safety_gate_passes_a_healthy_record)
{
    MasterSensorRecord r = record(25.0f);
    DecisionGateResult g = decision_safety_gate(&r, true, true);
    CHECK(g.go);
    CHECK_EQ(g.reason, REASON_NONE);
}

TEST(gps_fault_alone_never_blocks)
{
    MasterSensorRecord r = record(25.0f);
    r.health_flag        = HEALTH_NODEA_GPS_FAULT;
    CHECK(decision_safety_gate(&r, true, true).go);
}

TEST(any_other_health_flag_blocks_as_sensor_fault)
{
    const uint8_t flags[] = {HEALTH_NODEA_SOIL_FAULT,
                             HEALTH_NODEA_COMM_FAULT,
                             HEALTH_NODEB_BMP280_FAULT,
                             HEALTH_NODEB_RAIN_FAULT,
                             HEALTH_NODEB_RTC_FAULT,
                             HEALTH_NODEB_SD_FAULT,
                             (uint8_t)(HEALTH_NODEA_GPS_FAULT | HEALTH_NODEA_SOIL_FAULT)};
    for (uint8_t f : flags) {
        MasterSensorRecord r = record(25.0f);
        r.health_flag        = f;
        DecisionGateResult g = decision_safety_gate(&r, true, true);
        CHECK(!g.go);
        CHECK_EQ(g.reason, REASON_SENSOR_FAULT);
        CHECK_EQ(g.status, IRRIGATION_BLOCKED_SAFETY);
    }
}

TEST(safety_gates_fire_in_order)
{
    // Everything wrong at once: the sensor fault is reported first
    MasterSensorRecord r = record(NAN);
    CHECK_EQ(decision_safety_gate(&r, false, false).reason, REASON_SENSOR_FAULT);
    // Good data, battery and hardware both bad: battery first
    r = record(25.0f);
    CHECK_EQ(decision_safety_gate(&r, false, false).reason, REASON_LOW_BATTERY);
    CHECK_EQ(decision_safety_gate(&r, true, false).reason, REASON_ACTUATOR_FAULT);
    CHECK_EQ(decision_safety_gate(&r, true, false).status, IRRIGATION_BLOCKED_SAFETY);
}

// ── Stage 2: water balance (FAO-56) ────────────────────────────────────────

TEST(readme_worked_example)
{
    // FC 32 %, WP 14 %, MAD 50 %, root 0.4 m: TAW = 72 mm, RAW = 36 mm
    IrrigationDecision d = balance(22.5f);
    CHECK_NEAR(d.taw_mm, 72.0, 1e-3);
    CHECK_NEAR(d.raw_mm, 36.0, 1e-3);
    CHECK_NEAR(d.deficit_mm, 38.0, 1e-3);  // (0.32 - 0.225) x 0.4 m
}

TEST(deficit_never_goes_negative_above_field_capacity)
{
    CHECK_NEAR(balance(40.0f).deficit_mm, 0.0, 1e-6);
    CHECK_NEAR(balance(32.0f).deficit_mm, 0.0, 1e-6);
}

TEST(vpd_is_nan_without_humidity_and_computed_with_it)
{
    CHECK(isnan(balance(25.0f).vpd_kpa));

    FarmProfile p = profile();
    IrrigationDecision d;
    memset(&d, 0, sizeof(d));
    decision_water_balance(&p, 25.0f, 25.0f, 50.0f, &d);
    // Tetens: es(25 C) = 3.168 kPa, VPD at 50 % RH = 1.584 kPa
    CHECK_NEAR(d.vpd_kpa, 1.584, 0.005);
}

// ── Stage 3: operational gates ─────────────────────────────────────────────

TEST(all_gates_open_means_go)
{
    DecisionGateResult g = gate(open_inputs(20.0f), 20.0f);
    CHECK(g.go);
    CHECK_EQ(g.reason, REASON_NONE);
}

TEST(threshold_starts_at_raw_plus_margin)
{
    // Gate = RAW 36 + margin 2 = 38 mm, reached at 22.5 % VWC
    CHECK(gate(open_inputs(22.5f), 22.5f).go);
    DecisionGateResult g = gate(open_inputs(23.0f), 23.0f);  // deficit 36 mm
    CHECK(!g.go);
    CHECK_EQ(g.reason, REASON_BELOW_THRESHOLD);
    CHECK_EQ(g.status, IRRIGATION_NOT_REQUIRED);
}

TEST(manual_stop_beats_every_other_gate)
{
    DecisionGateInputs in = open_inputs(35.0f);
    in.manual_stop        = true;
    in.rainfall_mm        = 20.0f;
    in.ledger_gate        = LEDGER_GATE_IN_FLIGHT;
    in.command_path_ready = false;
    DecisionGateResult g  = gate(in, 35.0f);
    CHECK_EQ(g.reason, REASON_MANUAL_OVERRIDE);
    CHECK_EQ(g.status, IRRIGATION_BLOCKED_SAFETY);
}

TEST(rain_lock_needs_both_rain_and_a_wet_field)
{
    DecisionGateInputs in = open_inputs(32.0f);
    in.rainfall_mm        = 5.0f;  // exactly the lock limit
    CHECK_EQ(gate(in, 32.0f).reason, REASON_RAIN_LOCK);

    in             = open_inputs(20.0f);
    in.rainfall_mm = 50.0f;  // heavy rain but the soil is still dry: irrigate
    CHECK(gate(in, 20.0f).go);

    in             = open_inputs(32.0f);
    in.rainfall_mm = 4.9f;  // field at capacity, too little rain: not a rain lock
    CHECK_EQ(gate(in, 32.0f).reason, REASON_BELOW_THRESHOLD);
}

TEST(settle_time_after_watering)
{
    const uint32_t settle    = 90u * 60u;
    DecisionGateInputs in    = open_inputs(20.0f);
    in.last_irrigation_epoch = in.now_epoch - settle + 1;  // one second short
    DecisionGateResult g     = gate(in, 20.0f);
    CHECK_EQ(g.reason, REASON_STABILIZATION_DELAY);
    CHECK_EQ(g.status, IRRIGATION_NOT_REQUIRED);

    in.last_irrigation_epoch = in.now_epoch - settle;  // exactly the settle time: open
    CHECK(gate(in, 20.0f).go);

    in.last_irrigation_epoch = 0;  // never watered
    CHECK(gate(in, 20.0f).go);

    in.last_irrigation_epoch = in.now_epoch + 100;  // clock went backwards: do not block forever
    CHECK(gate(in, 20.0f).go);
}

TEST(ledger_gates_in_order)
{
    DecisionGateInputs in = open_inputs(20.0f);
    in.ledger_gate        = LEDGER_GATE_IN_FLIGHT;
    DecisionGateResult g  = gate(in, 20.0f);
    CHECK_EQ(g.reason, REASON_IN_PROGRESS);
    CHECK_EQ(g.status, IRRIGATION_IN_PROGRESS);  // the HMI shows the valve as open

    in.ledger_gate = LEDGER_GATE_COOLDOWN;
    g              = gate(in, 20.0f);
    CHECK_EQ(g.reason, REASON_FAULT_COOLDOWN);
    CHECK_EQ(g.status, IRRIGATION_BLOCKED_SAFETY);

    in.ledger_gate = LEDGER_GATE_DAILY_LIMIT;
    g              = gate(in, 20.0f);
    CHECK_EQ(g.reason, REASON_DAILY_LIMIT);
    CHECK_EQ(g.status, IRRIGATION_NOT_REQUIRED);
}

TEST(ledger_gate_comes_before_the_threshold)
{
    // A command in flight is reported even when the soil is already wet enough
    DecisionGateInputs in = open_inputs(30.0f);
    in.ledger_gate        = LEDGER_GATE_IN_FLIGHT;
    CHECK_EQ(gate(in, 30.0f).reason, REASON_IN_PROGRESS);
}

TEST(no_command_path_blocks_last)
{
    DecisionGateInputs in = open_inputs(20.0f);
    in.command_path_ready = false;
    DecisionGateResult g  = gate(in, 20.0f);
    CHECK_EQ(g.reason, REASON_LORA_FAULT);
    CHECK_EQ(g.status, IRRIGATION_BLOCKED_SAFETY);

    // ... but a wet field is reported as "not needed", not as a radio fault
    in                    = open_inputs(30.0f);
    in.command_path_ready = false;
    CHECK_EQ(gate(in, 30.0f).reason, REASON_BELOW_THRESHOLD);
}

// ── Stage 4: dose ──────────────────────────────────────────────────────────

TEST(dose_is_deficit_over_efficiency_times_area)
{
    FarmProfile p = profile();
    p.max_dose_l  = 1e9f;
    // 1 mm over 1 m2 = 1 L; 0.5 mm / 0.82 x 1200 m2 = 731.7 L
    CHECK_NEAR(decision_dose_l(&p, 0.5f, 1e9f, 1e9f), 0.5 / 0.82 * 1200.0, 0.05);
}

TEST(dose_caps_max_dose_pump_and_daily_budget)
{
    FarmProfile p    = profile();
    const float pump = 4.0f * 45.0f;  // 4 L/min for the 45 min runtime ceiling = 180 L
    // 38 mm deficit would be 55,610 L: the smallest cap wins
    CHECK_NEAR(decision_dose_l(&p, 38.0f, 1e9f, 1e9f), 2000.0, 1e-3);  // profile max dose
    CHECK_NEAR(decision_dose_l(&p, 38.0f, pump, 1e9f), 180.0, 1e-3);   // pump capacity
    CHECK_NEAR(decision_dose_l(&p, 38.0f, pump, 50.0f), 50.0, 1e-3);   // what is left today
}

TEST(no_dose_when_nothing_is_allowed)
{
    FarmProfile p = profile();
    CHECK_NEAR(decision_dose_l(&p, 38.0f, 180.0f, 0.0f), 0.0, 1e-6);   // daily budget used up
    CHECK_NEAR(decision_dose_l(&p, 0.0f, 180.0f, 100.0f), 0.0, 1e-6);  // no deficit
    CHECK_NEAR(decision_dose_l(&p, 38.0f, 180.0f, -5.0f), 0.0, 1e-6);  // never negative
}

int main()
{
    RUN(default_profile_is_valid);
    RUN(invalid_profiles_are_rejected);
    RUN(zero_efficiency_is_rejected);
    RUN(nan_in_any_profile_field_is_rejected);
    RUN(healthy_record_without_humidity_is_in_range);
    RUN(out_of_range_or_missing_values_are_rejected);
    RUN(day_number_and_rollover_offset);
    RUN(epoch_priority_gps_then_rtc_then_last_known);
    RUN(median_filter_warm_up_returns_raw_values);
    RUN(median_filter_rejects_a_single_spike);
    RUN(safety_gate_passes_a_healthy_record);
    RUN(gps_fault_alone_never_blocks);
    RUN(any_other_health_flag_blocks_as_sensor_fault);
    RUN(safety_gates_fire_in_order);
    RUN(readme_worked_example);
    RUN(deficit_never_goes_negative_above_field_capacity);
    RUN(vpd_is_nan_without_humidity_and_computed_with_it);
    RUN(all_gates_open_means_go);
    RUN(threshold_starts_at_raw_plus_margin);
    RUN(manual_stop_beats_every_other_gate);
    RUN(rain_lock_needs_both_rain_and_a_wet_field);
    RUN(settle_time_after_watering);
    RUN(ledger_gates_in_order);
    RUN(ledger_gate_comes_before_the_threshold);
    RUN(no_command_path_blocks_last);
    RUN(dose_is_deficit_over_efficiency_times_area);
    RUN(dose_caps_max_dose_pump_and_daily_budget);
    RUN(no_dose_when_nothing_is_allowed);
    return TEST_SUMMARY();
}
