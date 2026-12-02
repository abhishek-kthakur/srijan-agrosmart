#include "decision_core.h"

#include <math.h>
#include <string.h>

// ── Validation ─────────────────────────────────────────────────────────────

bool decision_profile_valid(const FarmProfile *p)
{
    // Every test is written as "inside the valid range", so a NaN (which compares false
    // against everything) fails it instead of slipping through.
    if (!(p->field_capacity_vwc > p->wilting_point_vwc)) return false;
    if (!(p->wilting_point_vwc >= MIN_VALID_VWC_PERCENT && p->field_capacity_vwc <= MAX_VALID_VWC_PERCENT))
        return false;
    if (!(p->mad_percent >= MIN_VALID_MAD_PERCENT && p->mad_percent <= MAX_VALID_MAD_PERCENT)) return false;
    // Efficiency divides the dose: 0 % would order an infinite volume.
    if (!(p->irrigation_efficiency > MIN_VALID_EFFICIENCY_PERCENT &&
          p->irrigation_efficiency <= MAX_VALID_EFFICIENCY_PERCENT))
        return false;
    if (!(p->root_depth_m > 0.0f && p->field_area_m2 > 0.0f)) return false;
    if (!(p->max_dose_l > 0.0f && p->max_daily_l > 0.0f)) return false;
    if (!(p->rain_lock_mm >= 0.0f)) return false;
    return true;
}

bool decision_sensor_ranges_ok(const MasterSensorRecord *r)
{
    // NaN compares false against every bound, so reject it explicitly: the soil
    // moisture value drives the whole dose calculation.
    if (isnan(r->vwc_percent)) return false;
    if (r->vwc_percent < MIN_VALID_VWC_PERCENT || r->vwc_percent > MAX_VALID_VWC_PERCENT) return false;
    // Humidity is optional: the BMP280 has none, so it is NaN on current hardware
    // (VPD is then reported as NaN). Only an actual out-of-range number is a fault.
    if (!isnan(r->humidity) && (r->humidity < MIN_VALID_HUMIDITY_PERCENT || r->humidity > MAX_VALID_HUMIDITY_PERCENT))
        return false;
    if (r->air_temp < MIN_VALID_TEMP_C || r->air_temp > MAX_VALID_TEMP_C) return false;
    // Reject NaN environment data: BMP280 or SEN0575 offline
    if (isnan(r->air_temp) || isnan(r->pressure)) return false;
    return true;
}

// ── Time ───────────────────────────────────────────────────────────────────

uint32_t decision_day_number(uint32_t epoch, uint32_t rollover_offset_s)
{
    if (epoch == 0) return 0;
    return (epoch + rollover_offset_s) / SECONDS_PER_DAY;
}

uint32_t decision_select_epoch(const MasterSensorRecord *r, uint32_t rtc_epoch, uint32_t last_epoch)
{
    if (r->timestamp_valid != 0) return r->timestamp_epoch;
    if (rtc_epoch != 0) return rtc_epoch;
    return last_epoch;
}

// ── VWC median filter ──────────────────────────────────────────────────────

void vwc_filter_init(VwcMedianFilter *f)
{
    memset(f, 0, sizeof(*f));
}

float vwc_filter_push(VwcMedianFilter *f, float value)
{
    f->buffer[f->index] = value;
    f->index            = (uint8_t)((f->index + 1) % VWC_MEDIAN_WINDOW);
    if (f->count < VWC_MEDIAN_WINDOW) f->count++;

    // Return the raw value until the window is full (warm-up phase)
    if (f->count < VWC_MEDIAN_WINDOW) return value;

    float sorted[VWC_MEDIAN_WINDOW];
    memcpy(sorted, f->buffer, sizeof(sorted));
    for (uint8_t i = 0; i < VWC_MEDIAN_WINDOW - 1; i++) {
        for (uint8_t j = 0; j < VWC_MEDIAN_WINDOW - i - 1; j++) {
            if (sorted[j] > sorted[j + 1]) {
                float tmp     = sorted[j];
                sorted[j]     = sorted[j + 1];
                sorted[j + 1] = tmp;
            }
        }
    }
    return sorted[VWC_MEDIAN_WINDOW / 2];
}

// ── Gates ──────────────────────────────────────────────────────────────────

static DecisionGateResult blocked(uint8_t reason, uint8_t status)
{
    DecisionGateResult r;
    r.go     = false;
    r.reason = reason;
    r.status = status;
    return r;
}

static DecisionGateResult pass()
{
    DecisionGateResult r;
    r.go     = true;
    r.reason = REASON_NONE;
    r.status = IRRIGATION_NOT_REQUIRED;
    return r;
}

DecisionGateResult decision_safety_gate(const MasterSensorRecord *r, bool node_c_battery_ok, bool node_c_hardware_ok)
{
    // GPS is location / time metadata only: the irrigation math never uses it, so a
    // missing fix must not block watering. Mask it out of the gate.
    const uint8_t blockingFlags = r->health_flag & (uint8_t)~HEALTH_NODEA_GPS_FAULT;

    if (blockingFlags != HEALTH_OK) return blocked(REASON_SENSOR_FAULT, IRRIGATION_BLOCKED_SAFETY);
    if (!decision_sensor_ranges_ok(r)) return blocked(REASON_SENSOR_FAULT, IRRIGATION_BLOCKED_SAFETY);
    if (!node_c_battery_ok) return blocked(REASON_LOW_BATTERY, IRRIGATION_BLOCKED_SAFETY);
    if (!node_c_hardware_ok) return blocked(REASON_ACTUATOR_FAULT, IRRIGATION_BLOCKED_SAFETY);
    return pass();
}

void decision_water_balance(const FarmProfile *p, float filtered_vwc_percent, float air_temp_c, float humidity_percent,
                            IrrigationDecision *d)
{
    const float fc  = p->field_capacity_vwc / 100.0f;
    const float wp  = p->wilting_point_vwc / 100.0f;
    const float mad = p->mad_percent / 100.0f;
    const float vwc = filtered_vwc_percent / 100.0f;

    d->taw_mm     = (fc - wp) * p->root_depth_m * 1000.0f;
    d->raw_mm     = d->taw_mm * mad;
    d->deficit_mm = fmaxf(0.0f, (fc - vwc) * p->root_depth_m * 1000.0f);

    // VPD needs relative humidity. Without a humidity sensor (current hardware) it is
    // reported as NaN instead of a fabricated number. Informational only: the dose
    // calculation does not use it.
    if (!isnan(humidity_percent)) {
        const float es_kpa = 0.6108f * expf((17.27f * air_temp_c) / (air_temp_c + 237.3f));
        d->vpd_kpa         = es_kpa * (1.0f - (humidity_percent / 100.0f));
    } else {
        d->vpd_kpa = NAN;
    }
}

DecisionGateResult decision_operational_gate(const FarmProfile *p, const IrrigationDecision *d,
                                             const DecisionGateInputs *in)
{
    // Operator pressed EMERGENCY STOP: stay stopped until released
    if (in->manual_stop) return blocked(REASON_MANUAL_OVERRIDE, IRRIGATION_BLOCKED_SAFETY);

    // Rain lock: it rained enough AND the field is already at field capacity
    if (in->rainfall_mm >= p->rain_lock_mm && in->filtered_vwc_percent >= p->field_capacity_vwc)
        return blocked(REASON_RAIN_LOCK, IRRIGATION_BLOCKED_SAFETY);

    // Settle time: the soil is still absorbing the previous dose
    const uint32_t settle_s = (uint32_t)p->stab_delay_min * 60u;
    if (in->last_irrigation_epoch != 0 && in->now_epoch > in->last_irrigation_epoch &&
        (in->now_epoch - in->last_irrigation_epoch) < settle_s)
        return blocked(REASON_STABILIZATION_DELAY, IRRIGATION_NOT_REQUIRED);

    // A command is already running: never queue a second one (the HMI shows the valve as open)
    if (in->ledger_gate == LEDGER_GATE_IN_FLIGHT) return blocked(REASON_IN_PROGRESS, IRRIGATION_IN_PROGRESS);

    // Back-off after a failed / lost cycle
    if (in->ledger_gate == LEDGER_GATE_COOLDOWN) return blocked(REASON_FAULT_COOLDOWN, IRRIGATION_BLOCKED_SAFETY);

    // Daily volume limit reached
    if (in->ledger_gate == LEDGER_GATE_DAILY_LIMIT) return blocked(REASON_DAILY_LIMIT, IRRIGATION_NOT_REQUIRED);

    // Deficit not yet large enough to justify irrigation
    if (d->deficit_mm < (d->raw_mm + ACTIVATION_MARGIN_MM))
        return blocked(REASON_BELOW_THRESHOLD, IRRIGATION_NOT_REQUIRED);

    // No fresh Node C heartbeat, so no valid freshness token to put on a command
    if (!in->command_path_ready) return blocked(REASON_LORA_FAULT, IRRIGATION_BLOCKED_SAFETY);

    return pass();
}

float decision_dose_l(const FarmProfile *p, float deficit_mm, float pump_capacity_l, float available_today_l)
{
    const float eff = p->irrigation_efficiency / 100.0f;
    float litres    = fminf((deficit_mm / eff) * p->field_area_m2, p->max_dose_l);
    litres          = fminf(litres, pump_capacity_l);    // never ask for more than the pump can deliver
    litres          = fminf(litres, available_today_l);  // daily budget
    return litres > 0.0f ? litres : 0.0f;
}
