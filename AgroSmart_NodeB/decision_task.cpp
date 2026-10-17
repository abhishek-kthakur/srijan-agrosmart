#include <Arduino.h>
#include <string.h>
#include <math.h>

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <Preferences.h>
#include "config.h"
#include "queues.h"
#include "sync.h"
#include "config_manager.h"
#include "enums.h"
#include "structs.h"
#include "tasks.h"
#include "esp_random.h"
#include "health_task.h"
#include "environment_task.h"
#include "irrigation_ledger.h"
#include "manual_stop.h"
#include "logger.h"

// =====================================================
// Persistent State
// =====================================================
static uint32_t current_epoch       = 0;

// Random boot token — ensures decision_id / command_id uniqueness even at epoch=0
// (cold boot, RTC not yet synced). Changes on every power-on so ids never collide.
static uint32_t decisionBootToken   = 0;

static uint32_t last_irrigation_epoch = 0;

// Water accounting + the single in-flight command (see irrigation_ledger.h).
static IrrigationLedger g_ledger;

static inline uint32_t uptimeSeconds() { return (uint32_t)(millis() / 1000UL); }

// Day number used to reset the daily total. 0 = wall-clock time unknown.
static uint32_t dayNumberFromEpoch(uint32_t epoch)
{
    if (epoch == 0) return 0;
    return (uint32_t)((epoch + (uint32_t)DAY_ROLLOVER_UTC_OFFSET_SEC) / SECONDS_PER_DAY);
}

// =====================================================
// NVS: the ledger (daily total, in-flight command) survives reboots and power cuts
// Namespace "decision", key "ledger" (binary blob, checksummed)
// =====================================================
static Preferences decisionNvs;

static void ledgerSave()
{
    ledger_seal(&g_ledger);
    if (!decisionNvs.begin("decision", false)) {
        LOG_ERROR("DECISION", "NVS open failed - ledger not persisted");
        return;
    }
    size_t n = decisionNvs.putBytes("ledger", &g_ledger, sizeof(g_ledger));
    decisionNvs.end();
    if (n != sizeof(g_ledger)) LOG_ERROR("DECISION", "NVS ledger write failed (%u of %u bytes)",
                                         (unsigned)n, (unsigned)sizeof(g_ledger));
}

static bool ledgerLoad(IrrigationLedger *out)
{
    if (!decisionNvs.begin("decision", true)) return false;      // namespace not created yet
    size_t n = decisionNvs.getBytes("ledger", out, sizeof(*out));
    decisionNvs.end();
    return (n == sizeof(*out)) && ledger_valid(out);
}

// =====================================================
// Validation Helpers
// =====================================================
static bool validateFarmProfile(const FarmProfile &p)
{
    if (p.field_capacity_vwc <= p.wilting_point_vwc)  return false;
    if (p.mad_percent        < MIN_VALID_MAD_PERCENT  ||
        p.mad_percent        > MAX_VALID_MAD_PERCENT)  return false;
    if (p.irrigation_efficiency < MIN_VALID_EFFICIENCY_PERCENT ||
        p.irrigation_efficiency > MAX_VALID_EFFICIENCY_PERCENT) return false;
    if (p.root_depth_m  <= 0.0f || p.field_area_m2 <= 0.0f) return false;
    if (p.max_dose_l    <= 0.0f || p.max_daily_l   <= 0.0f) return false;
    return true;
}

static bool validateSensorRanges(const MasterSensorRecord &r)
{
    // NaN compares false against every bound, so reject it explicitly: the soil
    // moisture value drives the whole dose calculation.
    if (isnan(r.vwc_percent))                              return false;
    if (r.vwc_percent < MIN_VALID_VWC_PERCENT ||
        r.vwc_percent > MAX_VALID_VWC_PERCENT)           return false;
    // Humidity is optional: the BMP280 has none, so it is NaN on current hardware
    // (VPD is then reported as NaN). Only an actual out-of-range number is a fault.
    if (!isnan(r.humidity) &&
        (r.humidity < MIN_VALID_HUMIDITY_PERCENT ||
         r.humidity > MAX_VALID_HUMIDITY_PERCENT))        return false;
    if (r.air_temp    < MIN_VALID_TEMP_C ||
        r.air_temp    > MAX_VALID_TEMP_C)                 return false;
    // Reject NAN environment data — BMP280 or SEN0575 offline
    if (isnan(r.air_temp) || isnan(r.pressure))           return false;
    return true;
}

// 5-sample circular median filter on VWC — dampens sensor spike noise
static float runMedianFilter(float value)
{
    static float   buffer[VWC_MEDIAN_WINDOW] = {0};
    static uint8_t index = 0;
    static uint8_t count = 0;

    buffer[index] = value;
    index = (index + 1) % VWC_MEDIAN_WINDOW;
    if (count < VWC_MEDIAN_WINDOW) count++;

    // Return raw value until window is full (warm-up phase)
    if (count < VWC_MEDIAN_WINDOW) return value;

    float sorted[VWC_MEDIAN_WINDOW];
    memcpy(sorted, buffer, sizeof(sorted));
    for (uint8_t i = 0; i < VWC_MEDIAN_WINDOW - 1; i++) {
        for (uint8_t j = 0; j < VWC_MEDIAN_WINDOW - i - 1; j++) {
            if (sorted[j] > sorted[j + 1]) {
                float tmp    = sorted[j];
                sorted[j]    = sorted[j + 1];
                sorted[j + 1] = tmp;
            }
        }
    }
    return sorted[VWC_MEDIAN_WINDOW / 2];
}

static void logDecisionEvent(const IrrigationDecision &d, uint8_t severity, const char *msg)
{
    if (logQueue == nullptr) return;

    SystemEventLog log;
    memset(&log, 0, sizeof(log));
    log.timestamp_epoch  = d.timestamp_epoch;
    log.boot_time_ms     = d.boot_time_ms;
    log.record_sequence  = d.record_sequence;
    log.timestamp_valid  = d.timestamp_valid;
    log.severity         = severity;
    strncpy(log.source, "DECISION_TASK", sizeof(log.source) - 1);
    snprintf(log.message, sizeof(log.message) - 1,
             "%s | R:0x%02X | RAW:%.1f | DEF:%.1f | L:%.1f",
             msg, d.decision_reason, d.raw_mm, d.deficit_mm, d.gross_required_l);
    pushLog(log);
}

// System-level event (not tied to one decision record) -> SD + cloud logs
static void logSystemEvent(uint8_t severity, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void logSystemEvent(uint8_t severity, const char *fmt, ...)
{
    SystemEventLog entry;
    memset(&entry, 0, sizeof(entry));
    entry.severity        = severity;
    entry.timestamp_epoch = current_epoch;
    entry.timestamp_valid = (current_epoch != 0);
    entry.boot_time_ms    = (uint32_t)millis();
    strncpy(entry.source, "DECISION_TASK", sizeof(entry.source) - 1);

    va_list ap;
    va_start(ap, fmt);
    vsnprintf(entry.message, sizeof(entry.message), fmt, ap);
    va_end(ap);
    pushLog(entry);
}

// =====================================================
// What was ordered, kept until its feedback arrives (to build the cloud irrigation_events row)
// =====================================================
struct InFlightInfo {
    bool     valid;
    char     command_id[24];
    char     decision_id[24];
    float    target_l;
    uint16_t max_runtime_sec;
    uint8_t  zone_id;
    float    moisture_before;
};
static InFlightInfo g_inflight = {};

// Queue one irrigation_events record for the cloud task (P2: fire-and-forget).
static void emitCloudEvent(const NodeCFeedback &fb)
{
    if (cloudEventQueue == nullptr) return;

    CloudIrrigationEvent ev;
    memset(&ev, 0, sizeof(ev));
    strncpy(ev.event_id,   fb.command_id, sizeof(ev.event_id) - 1);
    strncpy(ev.command_id, fb.command_id, sizeof(ev.command_id) - 1);
    ev.timestamp_epoch    = current_epoch;
    ev.delivered_volume_l = fb.delivered_volume_l;
    ev.flow_rate_lpm      = fb.flow_rate_lpm;
    ev.runtime_sec        = fb.runtime_sec;
    ev.battery_voltage    = fb.battery_voltage;
    ev.status_flag        = fb.status_flag;
    ev.moisture_before    = NAN;
    ev.moisture_after     = NAN;          // not measured yet (the learning layer is observation-only)

    if (g_inflight.valid && strncmp(g_inflight.command_id, fb.command_id, sizeof(ev.command_id) - 1) == 0) {
        strncpy(ev.decision_id, g_inflight.decision_id, sizeof(ev.decision_id) - 1);
        ev.target_volume_l  = g_inflight.target_l;
        ev.max_runtime_sec  = g_inflight.max_runtime_sec;
        ev.zone_id          = g_inflight.zone_id;
        ev.moisture_before  = g_inflight.moisture_before;
        g_inflight.valid    = false;
    } else {
        // A manual dose, or feedback that outlived a reboot: the order is unknown.
        ev.target_volume_l  = fb.delivered_volume_l;
        ev.zone_id          = activeProfile.default_zone_id;
    }
    xQueueSend(cloudEventQueue, &ev, 0);
}

// =====================================================
// Node C feedback -> ledger
// =====================================================
static void processFeedback(const NodeCFeedback &feedback)
{
    // lora_task made this one up: the command was never acknowledged, so we do not
    // know whether Node C ran it. Free the in-flight slot and back off, but leave the
    // id unsettled so a real (late) feedback is still counted.
    if (feedback.runtime_sec == FEEDBACK_SYNTH_NOACK_RUNTIME &&
        feedback.status_flag == IRRIGATION_FAILED)
    {
        if (ledger_abandon(&g_ledger, feedback.command_id)) {
            ledger_start_cooldown(&g_ledger, uptimeSeconds(), FAULT_COOLDOWN_SEC);
            logSystemEvent(ERR_LEVEL_3_CRITICAL, "Command %s never acknowledged by Node C: cooldown %dm",
                           feedback.command_id, FAULT_COOLDOWN_SEC / 60);
            ledgerSave();
        } else {
            LOG_WARN("DECISION", "Undelivered notice for %s ignored (not in flight)", feedback.command_id);
        }
        return;
    }

    LedgerFeedback outcome = ledger_feedback(&g_ledger, feedback.command_id,
                                             feedback.delivered_volume_l);
    if (outcome == LEDGER_FB_DUPLICATE) {
        LOG_WARN("DECISION", "Duplicate feedback ignored | cmd=%s", feedback.command_id);
        return;
    }

    const bool delivered = feedback.delivered_volume_l > 0.0f;
    const bool faulted   = (feedback.status_flag == IRRIGATION_FAILED ||
                            feedback.status_flag == IRRIGATION_ABORTED);

    if (outcome == LEDGER_FB_MATCHED) {
        // A cycle that ended in a fault, or reported "completed" while moving no water
        // (dead flow meter, empty tank), must not be retried every minute.
        if (faulted || !delivered) {
            ledger_start_cooldown(&g_ledger, uptimeSeconds(), FAULT_COOLDOWN_SEC);
            logSystemEvent(ERR_LEVEL_3_CRITICAL, "Irrigation fault st=0x%02X vol=%.0fL: cooldown %dm",
                           feedback.status_flag, feedback.delivered_volume_l, FAULT_COOLDOWN_SEC / 60);
        }
    } else {
        LOG_INFO("DECISION", "Feedback for untracked command %s (manual or late) - %.1f L counted",
                 feedback.command_id, feedback.delivered_volume_l);
    }

    emitCloudEvent(feedback);

    // Water was added: let the soil absorb it before measuring again.
    if (delivered) last_irrigation_epoch = current_epoch;

    ledgerSave();

    // Forward to SD /IRRIGATION CSV (P2: fire-and-forget)
    if (irrigationLogQueue != nullptr) {
        IrrigationFeedbackLog irrLog;
        irrLog.timestamp_epoch = current_epoch;
        irrLog.feedback        = feedback;
        xQueueSend(irrigationLogQueue, &irrLog, 0);
    }

    LOG_INFO("DECISION", "Node C ACK (%s): delivered=%.1f L | runtime=%u s | status=0x%02X | "
             "daily_total=%.1f L",
             outcome == LEDGER_FB_MATCHED ? "tracked" : "untracked",
             feedback.delivered_volume_l, feedback.runtime_sec, feedback.status_flag,
             g_ledger.daily_total_l);
}

// =====================================================
// Decision Task
// =====================================================
void vDecisionTask(void *pvParameters)
{
    // Abort at boot if the farm profile loaded from SD is structurally invalid
    if (!validateFarmProfile(activeProfile)) {
        LOG_ERROR("DECISION", "FATAL: activeProfile invalid — task halted.");
        vTaskDelete(NULL);
        return;
    }

    decisionBootToken = esp_random();

    // Restore the ledger — survives power loss mid-irrigation, so a reboot can
    // neither reset the daily cap nor forget a command that is still running.
    if (ledgerLoad(&g_ledger)) {
        ledger_after_restore(&g_ledger, uptimeSeconds(),
                             MAX_IRRIGATION_RUNTIME_SEC + INFLIGHT_TIMEOUT_MARGIN_SEC);
        LOG_INFO("DECISION", "Ledger restored: daily=%.1f L day=%lu in_flight=%u",
                 g_ledger.daily_total_l, (unsigned long)g_ledger.day_number,
                 (unsigned)g_ledger.in_flight);
    } else {
        ledger_init(&g_ledger);
        LOG_WARN("DECISION", "No valid ledger in NVS - starting with an empty one.");
    }

    // Largest volume the pump can physically deliver within the runtime limit.
    // Commanding more only guarantees a partial, time-limited cycle.
    const float pumpCapL = PUMP_RATED_LPM * ((float)MAX_IRRIGATION_RUNTIME_SEC / 60.0f);

    MasterSensorRecord sensorRecord;
    NodeCFeedback      feedback;
    uint32_t           commandCounter = 0;

    while (true)
    {
        // ── 1. Process all pending Node C feedback first ──────────────────────
        // feedbackQueue P0: receive every ACK before processing new sensor data
        // so the ledger is current when the gates run.
        if (feedbackQueue != nullptr) {
            while (xQueueReceive(feedbackQueue, &feedback, 0) == pdPASS) {
                processFeedback(feedback);
            }
        }

        // A command whose feedback never arrives must not block irrigation forever.
        if (ledger_tick(&g_ledger, uptimeSeconds())) {
            ledger_start_cooldown(&g_ledger, uptimeSeconds(), FAULT_COOLDOWN_SEC);
            ledgerSave();
            logSystemEvent(ERR_LEVEL_3_CRITICAL, "Command feedback lost: cooldown %dm",
                           FAULT_COOLDOWN_SEC / 60);
            LOG_ERROR("DECISION", "In-flight command timed out (no feedback) - cooldown started");
        }

        // ── 2. Wait for next sensor record (100 ms timeout) ──────────────────
        if (sensorQueue == nullptr ||
            xQueueReceive(sensorQueue, &sensorRecord, pdMS_TO_TICKS(100)) != pdPASS)
        {
            healthPing(HTASK_DEC);   // still alive even when queue is dry
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        // Ping AFTER successfully receiving — proves the loop is iterating
        healthPing(HTASK_DEC);

        // Epoch priority: 1) Node A GPS time (most accurate)
        //                 2) Node B DS3231 (local fallback)
        //                 3) Keep last known epoch (better than 0)
        if (sensorRecord.timestamp_valid != 0) {
            current_epoch = sensorRecord.timestamp_epoch;
        } else {
            uint32_t nodeBEpoch = getNodeBEpoch();
            if (nodeBEpoch != 0) current_epoch = nodeBEpoch;
            // else: keep current_epoch as-is — stale but better than zero
        }

        // Stamp the record itself when Node A had no GPS time, so
        // sensor_records / SD CSV rows don't land at epoch 0 (1970).
        if (sensorRecord.timestamp_valid == 0 && current_epoch != 0) {
            sensorRecord.timestamp_epoch = current_epoch;
            sensorRecord.timestamp_valid = 1;
        }

        // ── 3. Build skeleton decision record ────────────────────────────────
        IrrigationDecision decision{};

        // Unique PK: use epoch when valid; fall back to boot token + millis()
        // so cold-boot decisions (epoch=0) never collide across reboots.
        if (current_epoch != 0) {
            snprintf(decision.decision_id, sizeof(decision.decision_id),
                     "DEC_%08lX_%04lX",
                     (unsigned long)current_epoch,
                     (unsigned long)(decisionBootToken & 0xFFFF));
        } else {
            snprintf(decision.decision_id, sizeof(decision.decision_id),
                     "DEC_%04lX%08lX",
                     (unsigned long)(decisionBootToken & 0xFFFF),
                     (unsigned long)millis());
        }
        strncpy(decision.record_id,      sensorRecord.record_id,
                sizeof(decision.record_id) - 1);
        decision.timestamp_epoch  = current_epoch;
        decision.boot_time_ms     = sensorRecord.boot_time_ms;
        decision.record_sequence  = sensorRecord.record_sequence;
        decision.timestamp_valid  = sensorRecord.timestamp_valid;

        // ── 4. Safety gate cascade ────────────────────────────────────────────
        // Each gate sets reason + status then falls through to dispatch.
        // No nested else-chains — first failing gate wins.

        bool doIrrigate = false;  // set true only if ALL gates pass

        // GPS is location/time metadata only — irrigation math never uses it,
        // so a missing fix must not block watering. Mask it out of the gate.
        const uint8_t blockingFlags = sensorRecord.health_flag & (uint8_t)~HEALTH_NODEA_GPS_FAULT;

        if (blockingFlags != HEALTH_OK) {
            // Node A or Node B sensor fault — do not trust the data
            decision.decision_reason = REASON_SENSOR_FAULT;
            decision.status_flag     = IRRIGATION_BLOCKED_SAFETY;
            LOG_WARN("DECISION", "BLOCKED: sensor health_flag=0x%02X",
                     sensorRecord.health_flag);
        }
        else if (!validateSensorRanges(sensorRecord)) {
            // Out-of-range reading or NAN from offline BMP280/ENV sensor
            decision.decision_reason = REASON_SENSOR_FAULT;
            decision.status_flag     = IRRIGATION_BLOCKED_SAFETY;
            LOG_WARN("DECISION", "BLOCKED: sensor value out of valid range");
        }
        else if (!isNodeCBatteryOk()) {
            // Battery gate closed by health_task (voltage < 11.2 V or Node C dropout)
            decision.decision_reason = REASON_LOW_BATTERY;
            decision.status_flag     = IRRIGATION_BLOCKED_SAFETY;
            LOG_WARN("DECISION", "BLOCKED: Node C battery gate closed");
        }
        else if (!isNodeCHardwareOk()) {
            // Node C reports a welded relay / leaking valve / dead battery monitor: fail closed.
            decision.decision_reason = REASON_ACTUATOR_FAULT;
            decision.status_flag     = IRRIGATION_BLOCKED_SAFETY;
            LOG_WARN("DECISION", "BLOCKED: Node C reports an actuator hardware fault");
        }
        else {
            // ── 5. Agronomic math ─────────────────────────────────────────────
            ledger_roll_day(&g_ledger, dayNumberFromEpoch(current_epoch));

            float filteredVwc = runMedianFilter(sensorRecord.vwc_percent);
            float fc  = activeProfile.field_capacity_vwc  / 100.0f;
            float wp  = activeProfile.wilting_point_vwc   / 100.0f;
            float mad = activeProfile.mad_percent          / 100.0f;
            float eff = activeProfile.irrigation_efficiency / 100.0f;
            float vwc = filteredVwc                        / 100.0f;

            decision.taw_mm     = (fc - wp) * activeProfile.root_depth_m * 1000.0f;
            decision.raw_mm     = decision.taw_mm * mad;
            decision.deficit_mm = fmaxf(0.0f, (fc - vwc) * activeProfile.root_depth_m * 1000.0f);

            // VPD needs relative humidity. Without a humidity sensor (current
            // hardware) it is reported as NaN instead of a fabricated number.
            // It is informational only: the dose calculation does not use it.
            if (!isnan(sensorRecord.humidity)) {
                float es_kpa = 0.6108f * expf((17.27f * sensorRecord.air_temp) /
                                              (sensorRecord.air_temp + 237.3f));
                decision.vpd_kpa = es_kpa * (1.0f - (sensorRecord.humidity / 100.0f));
            } else {
                decision.vpd_kpa = NAN;
            }

            // ── 6. Operational gates (in priority order) ──────────────────────
            float availableL = 0.0f;
            LedgerGate ledgerGate = ledger_gate(&g_ledger, activeProfile.max_daily_l,
                                                uptimeSeconds(), &availableL);

            // Gate M: operator pressed EMERGENCY STOP — stay stopped until released
            if (manualStopActive(millis()))
            {
                decision.decision_reason = REASON_MANUAL_OVERRIDE;
                decision.status_flag     = IRRIGATION_BLOCKED_SAFETY;
                LOG_WARN("DECISION", "MANUAL STOP latched - automatic irrigation suspended");
            }
            // Gate A: Rain lock — field already saturated
            else if (sensorRecord.rainfall >= activeProfile.rain_lock_mm &&
                filteredVwc >= activeProfile.field_capacity_vwc)
            {
                decision.decision_reason = REASON_RAIN_LOCK;
                decision.status_flag     = IRRIGATION_BLOCKED_SAFETY;
                LOG_WARN("DECISION", "RAIN LOCK: rainfall=%.1f mm  VWC=%.1f%%",
                         sensorRecord.rainfall, filteredVwc);
            }
            // Gate B: Stabilization delay — soil still absorbing previous dose
            else if (last_irrigation_epoch != 0 && current_epoch > last_irrigation_epoch &&
                     (current_epoch - last_irrigation_epoch) <
                     (uint32_t)(activeProfile.stab_delay_min * 60UL))
            {
                uint32_t remaining = (activeProfile.stab_delay_min * 60UL) -
                                     (current_epoch - last_irrigation_epoch);
                decision.decision_reason = REASON_STABILIZATION_DELAY;
                decision.status_flag     = IRRIGATION_NOT_REQUIRED;
                LOG_INFO("DECISION", "STAB DELAY: %lu s remaining",
                         (unsigned long)remaining);
            }
            // Gate C1: A command is already running — never queue a second one
            else if (ledgerGate == LEDGER_GATE_IN_FLIGHT)
            {
                decision.decision_reason = REASON_IN_PROGRESS;
                decision.status_flag     = IRRIGATION_IN_PROGRESS;   // HMI shows the valve as open
                LOG_INFO("DECISION", "IN PROGRESS: command %s awaiting feedback", g_ledger.flight_id);
            }
            // Gate C2: Back-off after a failed / lost cycle
            else if (ledgerGate == LEDGER_GATE_COOLDOWN)
            {
                decision.decision_reason = REASON_FAULT_COOLDOWN;
                decision.status_flag     = IRRIGATION_BLOCKED_SAFETY;
                LOG_WARN("DECISION", "FAULT COOLDOWN active after a failed irrigation cycle");
            }
            // Gate C3: Daily volume limit
            else if (ledgerGate == LEDGER_GATE_DAILY_LIMIT)
            {
                decision.decision_reason = REASON_DAILY_LIMIT;
                decision.status_flag     = IRRIGATION_NOT_REQUIRED;
                LOG_WARN("DECISION", "DAILY LIMIT: used=%.1f >= max=%.1f L",
                         g_ledger.daily_total_l, activeProfile.max_daily_l);
            }
            // Gate D: Deficit not yet large enough to justify irrigation
            else if (decision.deficit_mm < (decision.raw_mm + ACTIVATION_MARGIN_MM))
            {
                decision.decision_reason = REASON_BELOW_THRESHOLD;
                decision.status_flag     = IRRIGATION_NOT_REQUIRED;
                LOG_INFO("DECISION", "BELOW THRESHOLD: deficit=%.1f mm < gate=%.1f mm",
                         decision.deficit_mm, decision.raw_mm + ACTIVATION_MARGIN_MM);
            }
            // Gate E: no fresh Node C heartbeat, so no valid freshness token to put on a command
            else if (!loraCommandPathReady())
            {
                decision.decision_reason = REASON_LORA_FAULT;
                decision.status_flag     = IRRIGATION_BLOCKED_SAFETY;
                LOG_WARN("DECISION", "BLOCKED: no recent Node C heartbeat (command path not ready)");
            }
            else {
                // ── All gates passed — calculate dose and issue command ────────
                float liters = fminf((decision.deficit_mm / eff) * activeProfile.field_area_m2,
                                     activeProfile.max_dose_l);
                liters = fminf(liters, pumpCapL);      // never ask for more than the pump can deliver
                liters = fminf(liters, availableL);    // daily budget

                if (liters > 0.0f) {
                    decision.gross_required_l    = liters;
                    decision.irrigation_required = 1;
                    decision.decision_reason     = REASON_DEFICIT_EXCEEDED;
                    decision.status_flag         = IRRIGATION_IN_PROGRESS;

                    NodeCCommand cmd{};
                    cmd.target_volume_l = liters;
                    cmd.max_runtime_sec = MAX_IRRIGATION_RUNTIME_SEC;
                    cmd.zone_id         = activeProfile.default_zone_id;
                    // CMD_<boot token>_<time>_<counter>: unique across reboots even with no RTC
                    snprintf(cmd.command_id, sizeof(cmd.command_id),
                             "CMD_%04lX_%08lX_%03lX",
                             (unsigned long)(decisionBootToken & 0xFFFF),
                             (unsigned long)(current_epoch != 0 ? current_epoch : uptimeSeconds()),
                             (unsigned long)(++commandCounter & 0xFFF));

                    // Record + persist the command BEFORE it can reach the radio, then queue it.
                    const uint32_t timeoutS = (uint32_t)cmd.max_runtime_sec + INFLIGHT_TIMEOUT_MARGIN_SEC;
                    if (ledger_issue(&g_ledger, cmd.command_id, liters, uptimeSeconds(), timeoutS)) {
                        ledgerSave();
                        if (commandQueue != nullptr &&
                            xQueueSend(commandQueue, &cmd, pdMS_TO_TICKS(10)) == pdPASS)
                        {
                            doIrrigate = true;
                            g_inflight.valid = true;
                            strncpy(g_inflight.command_id, cmd.command_id, sizeof(g_inflight.command_id) - 1);
                            g_inflight.command_id[sizeof(g_inflight.command_id) - 1] = '\0';
                            strncpy(g_inflight.decision_id, decision.decision_id, sizeof(g_inflight.decision_id) - 1);
                            g_inflight.decision_id[sizeof(g_inflight.decision_id) - 1] = '\0';
                            g_inflight.target_l        = liters;
                            g_inflight.max_runtime_sec = cmd.max_runtime_sec;
                            g_inflight.zone_id         = cmd.zone_id;
                            g_inflight.moisture_before = filteredVwc;
                            LOG_INFO("DECISION", "IRRIGATE: %.1f L → cmd=%s | daily_used=%.1f L",
                                     liters, cmd.command_id, g_ledger.daily_total_l);
                        } else {
                            // commandQueue full — LoRa task is behind. Take the command back.
                            ledger_cancel(&g_ledger);
                            ledgerSave();
                            decision.decision_reason = REASON_INTERNAL_FAULT;
                            decision.status_flag     = IRRIGATION_FAILED;
                            LOG_ERROR("DECISION", "commandQueue full — command dropped");
                        }
                    } else {
                        decision.decision_reason = REASON_INTERNAL_FAULT;
                        decision.status_flag     = IRRIGATION_FAILED;
                        LOG_ERROR("DECISION", "ledger refused command %s", cmd.command_id);
                    }
                }
            }
        }

        // ── 7. Audit log ──────────────────────────────────────────────────────
        uint8_t logSeverity = doIrrigate
                              ? ERR_LEVEL_1_INFO
                              : (decision.status_flag == IRRIGATION_BLOCKED_SAFETY
                                 ? ERR_LEVEL_2_OPERATIONAL
                                 : ERR_LEVEL_1_INFO);
        logDecisionEvent(decision, logSeverity, "Decision finalized");

        // ── 7b. UART dispatch to Pi Pico — live soil/NPK/env + decision ────────
        dispatchSensorPacket(sensorRecord);
        dispatchDecisionPacket(decision);

        // ── 8. Push CloudPayload to cloud + SD queues ─────────────────────────
        // Archive every record regardless of outcome — analytics require the
        // full picture including BLOCKED and NOT_REQUIRED decisions.
        {
            CloudPayload payload;
            payload.sensorRecord = sensorRecord;
            payload.decision     = decision;
            payload.hasDecision  = true;   // always — decision_reason tells the story

            // Cloud: P2 — 10 ms timeout, drop if full (cloud has its own retry cycle)
            if (cloudQueue != nullptr) {
                if (xQueueSend(cloudQueue, &payload, pdMS_TO_TICKS(10)) != pdPASS) {
                    LOG_WARN("DECISION", "cloudQueue full — payload dropped");
                }
            }

            // SD: P2 — fire-and-forget (cloud copy is primary; SD is local archive)
            if (sdQueue != nullptr) {
                if (xQueueSend(sdQueue, &payload, 0) != pdPASS) {
                    LOG_WARN("DECISION", "sdQueue full — SD payload dropped");
                }
            }
        }

        vTaskDelay(pdMS_TO_TICKS(50));
    }
}
