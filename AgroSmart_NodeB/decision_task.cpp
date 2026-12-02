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
#include "decision_core.h"
#include "manual_stop.h"
#include "logger.h"

// =====================================================
// Persistent State
// =====================================================
static uint32_t current_epoch = 0;

// Random boot token — ensures decision_id / command_id uniqueness even at epoch=0
// (cold boot, RTC not yet synced). Changes on every power-on so ids never collide.
static uint32_t decisionBootToken = 0;

static uint32_t last_irrigation_epoch = 0;

// Water accounting + the single in-flight command (see irrigation_ledger.h).
static IrrigationLedger g_ledger;

// Soil-moisture spike filter (see decision_core.h). Zero-initialised = empty window.
static VwcMedianFilter g_vwcFilter;

static inline uint32_t uptimeSeconds()
{
    return (uint32_t)(millis() / 1000UL);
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
    if (n != sizeof(g_ledger))
        LOG_ERROR("DECISION", "NVS ledger write failed (%u of %u bytes)", (unsigned)n, (unsigned)sizeof(g_ledger));
}

static bool ledgerLoad(IrrigationLedger *out)
{
    if (!decisionNvs.begin("decision", true)) return false;  // namespace not created yet
    size_t n = decisionNvs.getBytes("ledger", out, sizeof(*out));
    decisionNvs.end();
    return (n == sizeof(*out)) && ledger_valid(out);
}

// Epoch of the last irrigation that delivered water (key "settle"). Kept in NVS so the
// settle gate still holds after a reboot right after watering. Wall-clock time, so it
// survives the restart (uptime does not); 0 = never watered or time unknown.
static void settleSave(uint32_t epoch)
{
    if (!decisionNvs.begin("decision", false)) {
        LOG_ERROR("DECISION", "NVS open failed - settle time not persisted");
        return;
    }
    if (decisionNvs.putULong("settle", epoch) != sizeof(uint32_t))
        LOG_ERROR("DECISION", "NVS settle time write failed");
    decisionNvs.end();
}

static uint32_t settleLoad()
{
    if (!decisionNvs.begin("decision", true)) return 0;  // namespace not created yet
    uint32_t epoch = decisionNvs.isKey("settle") ? (uint32_t)decisionNvs.getULong("settle", 0) : 0;
    decisionNvs.end();
    return epoch;
}

static void logDecisionEvent(const IrrigationDecision &d, uint8_t severity, const char *msg)
{
    if (logQueue == nullptr) return;

    SystemEventLog log;
    memset(&log, 0, sizeof(log));
    log.timestamp_epoch = d.timestamp_epoch;
    log.boot_time_ms    = d.boot_time_ms;
    log.record_sequence = d.record_sequence;
    log.timestamp_valid = d.timestamp_valid;
    log.severity        = severity;
    strncpy(log.source, "DECISION_TASK", sizeof(log.source) - 1);
    snprintf(log.message, sizeof(log.message) - 1, "%s | R:0x%02X | RAW:%.1f | DEF:%.1f | L:%.1f", msg,
             d.decision_reason, d.raw_mm, d.deficit_mm, d.gross_required_l);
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
    bool valid;
    char command_id[24];
    char decision_id[24];
    float target_l;
    uint16_t max_runtime_sec;
    uint8_t zone_id;
    float moisture_before;
};
static InFlightInfo g_inflight = {};

// Queue one irrigation_events record for the cloud task (P2: fire-and-forget).
static void emitCloudEvent(const NodeCFeedback &fb)
{
    if (cloudEventQueue == nullptr) return;

    CloudIrrigationEvent ev;
    memset(&ev, 0, sizeof(ev));
    strncpy(ev.event_id, fb.command_id, sizeof(ev.event_id) - 1);
    strncpy(ev.command_id, fb.command_id, sizeof(ev.command_id) - 1);
    ev.timestamp_epoch    = current_epoch;
    ev.delivered_volume_l = fb.delivered_volume_l;
    ev.flow_rate_lpm      = fb.flow_rate_lpm;
    ev.runtime_sec        = fb.runtime_sec;
    ev.battery_voltage    = fb.battery_voltage;
    ev.status_flag        = fb.status_flag;
    ev.moisture_before    = NAN;
    ev.moisture_after     = NAN;  // not measured yet (the learning layer is observation-only)

    if (g_inflight.valid && strncmp(g_inflight.command_id, fb.command_id, sizeof(ev.command_id) - 1) == 0) {
        strncpy(ev.decision_id, g_inflight.decision_id, sizeof(ev.decision_id) - 1);
        ev.target_volume_l = g_inflight.target_l;
        ev.max_runtime_sec = g_inflight.max_runtime_sec;
        ev.zone_id         = g_inflight.zone_id;
        ev.moisture_before = g_inflight.moisture_before;
        g_inflight.valid   = false;
    } else {
        // A manual dose, or feedback that outlived a reboot: the order is unknown.
        ev.target_volume_l = fb.delivered_volume_l;
        ev.zone_id         = activeProfile.default_zone_id;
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
    if (feedback.runtime_sec == FEEDBACK_SYNTH_NOACK_RUNTIME && feedback.status_flag == IRRIGATION_FAILED) {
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

    LedgerFeedback outcome = ledger_feedback(&g_ledger, feedback.command_id, feedback.delivered_volume_l);
    if (outcome == LEDGER_FB_DUPLICATE) {
        LOG_WARN("DECISION", "Duplicate feedback ignored | cmd=%s", feedback.command_id);
        return;
    }

    const bool delivered = feedback.delivered_volume_l > 0.0f;
    const bool faulted   = (feedback.status_flag == IRRIGATION_FAILED || feedback.status_flag == IRRIGATION_ABORTED);

    if (outcome == LEDGER_FB_MATCHED) {
        // A cycle that ended in a fault, or reported "completed" while moving no water
        // (dead flow meter, empty tank), must not be retried every minute.
        if (faulted || !delivered) {
            ledger_start_cooldown(&g_ledger, uptimeSeconds(), FAULT_COOLDOWN_SEC);
            logSystemEvent(ERR_LEVEL_3_CRITICAL, "Irrigation fault st=0x%02X vol=%.0fL: cooldown %dm",
                           feedback.status_flag, feedback.delivered_volume_l, FAULT_COOLDOWN_SEC / 60);
        }
    } else {
        LOG_INFO("DECISION", "Feedback for untracked command %s (manual or late) - %.1f L counted", feedback.command_id,
                 feedback.delivered_volume_l);
    }

    emitCloudEvent(feedback);

    // Water was added: let the soil absorb it before measuring again. Persisted so a reboot
    // does not cut the settle time short.
    if (delivered && current_epoch != 0) {
        last_irrigation_epoch = current_epoch;
        settleSave(last_irrigation_epoch);
    }

    ledgerSave();

    // Forward to SD /IRRIGATION CSV (P2: fire-and-forget)
    if (irrigationLogQueue != nullptr) {
        IrrigationFeedbackLog irrLog;
        irrLog.timestamp_epoch = current_epoch;
        irrLog.feedback        = feedback;
        xQueueSend(irrigationLogQueue, &irrLog, 0);
    }

    LOG_INFO("DECISION",
             "Node C ACK (%s): delivered=%.1f L | runtime=%u s | status=0x%02X | "
             "daily_total=%.1f L",
             outcome == LEDGER_FB_MATCHED ? "tracked" : "untracked", feedback.delivered_volume_l, feedback.runtime_sec,
             feedback.status_flag, g_ledger.daily_total_l);
}

// =====================================================
// Serial log of a blocked decision (the rules themselves are in decision_core)
// =====================================================
static void logSafetyBlock(uint8_t reason, uint8_t healthFlag)
{
    switch (reason) {
        case REASON_SENSOR_FAULT:
            if ((healthFlag & (uint8_t)~HEALTH_NODEA_GPS_FAULT) != HEALTH_OK)
                LOG_WARN("DECISION", "BLOCKED: sensor health_flag=0x%02X", healthFlag);
            else
                LOG_WARN("DECISION", "BLOCKED: sensor value out of valid range");
            break;
        case REASON_LOW_BATTERY: LOG_WARN("DECISION", "BLOCKED: Node C battery gate closed"); break;
        case REASON_ACTUATOR_FAULT: LOG_WARN("DECISION", "BLOCKED: Node C reports an actuator hardware fault"); break;
        default: LOG_WARN("DECISION", "BLOCKED: reason 0x%02X", reason); break;
    }
}

static void logOperationalBlock(uint8_t reason, const IrrigationDecision &d, const DecisionGateInputs &in)
{
    switch (reason) {
        case REASON_MANUAL_OVERRIDE:
            LOG_WARN("DECISION", "MANUAL STOP latched - automatic irrigation suspended");
            break;
        case REASON_RAIN_LOCK:
            LOG_WARN("DECISION", "RAIN LOCK: rainfall=%.1f mm  VWC=%.1f%%", in.rainfall_mm, in.filtered_vwc_percent);
            break;
        case REASON_STABILIZATION_DELAY:
            LOG_INFO("DECISION", "STAB DELAY: %lu s remaining",
                     (unsigned long)((uint32_t)activeProfile.stab_delay_min * 60u -
                                     (in.now_epoch - in.last_irrigation_epoch)));
            break;
        case REASON_IN_PROGRESS:
            LOG_INFO("DECISION", "IN PROGRESS: command %s awaiting feedback", g_ledger.flight_id);
            break;
        case REASON_FAULT_COOLDOWN:
            LOG_WARN("DECISION", "FAULT COOLDOWN active after a failed irrigation cycle");
            break;
        case REASON_DAILY_LIMIT:
            LOG_WARN("DECISION", "DAILY LIMIT: used=%.1f >= max=%.1f L", g_ledger.daily_total_l,
                     activeProfile.max_daily_l);
            break;
        case REASON_BELOW_THRESHOLD:
            LOG_INFO("DECISION", "BELOW THRESHOLD: deficit=%.1f mm < gate=%.1f mm", d.deficit_mm,
                     d.raw_mm + ACTIVATION_MARGIN_MM);
            break;
        case REASON_LORA_FAULT:
            LOG_WARN("DECISION", "BLOCKED: no recent Node C heartbeat (command path not ready)");
            break;
        default: LOG_WARN("DECISION", "BLOCKED: reason 0x%02X", reason); break;
    }
}

// =====================================================
// Decision Task
// =====================================================
void vDecisionTask(void *pvParameters)
{
    // Abort at boot if the farm profile loaded from SD is structurally invalid
    if (!decision_profile_valid(&activeProfile)) {
        LOG_ERROR("DECISION", "FATAL: activeProfile invalid — task halted.");
        vTaskDelete(NULL);
        return;
    }

    decisionBootToken = esp_random();

    // Restore the ledger — survives power loss mid-irrigation, so a reboot can
    // neither reset the daily cap nor forget a command that is still running.
    if (ledgerLoad(&g_ledger)) {
        ledger_after_restore(&g_ledger, uptimeSeconds(), MAX_IRRIGATION_RUNTIME_SEC + INFLIGHT_TIMEOUT_MARGIN_SEC);
        LOG_INFO("DECISION", "Ledger restored: daily=%.1f L day=%lu in_flight=%u", g_ledger.daily_total_l,
                 (unsigned long)g_ledger.day_number, (unsigned)g_ledger.in_flight);
    } else {
        ledger_init(&g_ledger);
        LOG_WARN("DECISION", "No valid ledger in NVS - starting with an empty one.");
    }

    last_irrigation_epoch = settleLoad();
    if (last_irrigation_epoch != 0)
        LOG_INFO("DECISION", "Settle time restored: last irrigation at epoch %lu",
                 (unsigned long)last_irrigation_epoch);

    // Largest volume the pump can physically deliver within the runtime limit.
    // Commanding more only guarantees a partial, time-limited cycle.
    const float pumpCapL = PUMP_RATED_LPM * ((float)MAX_IRRIGATION_RUNTIME_SEC / 60.0f);

    MasterSensorRecord sensorRecord;
    NodeCFeedback feedback;
    uint32_t commandCounter = 0;

    while (true) {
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
            logSystemEvent(ERR_LEVEL_3_CRITICAL, "Command feedback lost: cooldown %dm", FAULT_COOLDOWN_SEC / 60);
            LOG_ERROR("DECISION", "In-flight command timed out (no feedback) - cooldown started");
        }

        // ── 2. Wait for next sensor record (100 ms timeout) ──────────────────
        if (sensorQueue == nullptr || xQueueReceive(sensorQueue, &sensorRecord, pdMS_TO_TICKS(100)) != pdPASS) {
            healthPing(HTASK_DEC);  // still alive even when queue is dry
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        // Ping AFTER successfully receiving — proves the loop is iterating
        healthPing(HTASK_DEC);

        // Epoch priority: Node A GPS time, then Node B DS3231, then the last known epoch.
        // The RTC is read only when the record carries no time of its own.
        current_epoch =
            decision_select_epoch(&sensorRecord, sensorRecord.timestamp_valid ? 0 : getNodeBEpoch(), current_epoch);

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
            snprintf(decision.decision_id, sizeof(decision.decision_id), "DEC_%08lX_%04lX",
                     (unsigned long)current_epoch, (unsigned long)(decisionBootToken & 0xFFFF));
        } else {
            snprintf(decision.decision_id, sizeof(decision.decision_id), "DEC_%04lX%08lX",
                     (unsigned long)(decisionBootToken & 0xFFFF), (unsigned long)millis());
        }
        strncpy(decision.record_id, sensorRecord.record_id, sizeof(decision.record_id) - 1);
        decision.timestamp_epoch = current_epoch;
        decision.boot_time_ms    = sensorRecord.boot_time_ms;
        decision.record_sequence = sensorRecord.record_sequence;
        decision.timestamp_valid = sensorRecord.timestamp_valid;

        // ── 4. Safety gates (decision_core.h): first failing gate wins ─────────
        bool doIrrigate = false;  // set true only if ALL gates pass

        DecisionGateResult gate = decision_safety_gate(&sensorRecord, isNodeCBatteryOk(), isNodeCHardwareOk());
        if (!gate.go) {
            decision.decision_reason = gate.reason;
            decision.status_flag     = gate.status;
            logSafetyBlock(gate.reason, sensorRecord.health_flag);
        } else {
            // ── 5. Agronomic math ─────────────────────────────────────────────
            ledger_roll_day(&g_ledger, decision_day_number(current_epoch, (uint32_t)DAY_ROLLOVER_UTC_OFFSET_SEC));

            const float filteredVwc = vwc_filter_push(&g_vwcFilter, sensorRecord.vwc_percent);
            decision_water_balance(&activeProfile, filteredVwc, sensorRecord.air_temp, sensorRecord.humidity,
                                   &decision);

            // ── 6. Operational gates (in priority order) ──────────────────────
            float availableL = 0.0f;

            DecisionGateInputs in;
            in.manual_stop           = manualStopActive(millis());
            in.rainfall_mm           = sensorRecord.rainfall;
            in.filtered_vwc_percent  = filteredVwc;
            in.now_epoch             = current_epoch;
            in.last_irrigation_epoch = last_irrigation_epoch;
            in.ledger_gate           = ledger_gate(&g_ledger, activeProfile.max_daily_l, uptimeSeconds(), &availableL);
            in.command_path_ready    = loraCommandPathReady();

            gate = decision_operational_gate(&activeProfile, &decision, &in);
            if (!gate.go) {
                decision.decision_reason = gate.reason;
                decision.status_flag     = gate.status;
                logOperationalBlock(gate.reason, decision, in);
            } else {
                // ── All gates passed — calculate dose and issue command ────────
                const float liters = decision_dose_l(&activeProfile, decision.deficit_mm, pumpCapL, availableL);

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
                    snprintf(cmd.command_id, sizeof(cmd.command_id), "CMD_%04lX_%08lX_%03lX",
                             (unsigned long)(decisionBootToken & 0xFFFF),
                             (unsigned long)(current_epoch != 0 ? current_epoch : uptimeSeconds()),
                             (unsigned long)(++commandCounter & 0xFFF));

                    // Record + persist the command BEFORE it can reach the radio, then queue it.
                    const uint32_t timeoutS = (uint32_t)cmd.max_runtime_sec + INFLIGHT_TIMEOUT_MARGIN_SEC;
                    if (ledger_issue(&g_ledger, cmd.command_id, liters, uptimeSeconds(), timeoutS)) {
                        ledgerSave();
                        if (commandQueue != nullptr && xQueueSend(commandQueue, &cmd, pdMS_TO_TICKS(10)) == pdPASS) {
                            doIrrigate       = true;
                            g_inflight.valid = true;
                            strncpy(g_inflight.command_id, cmd.command_id, sizeof(g_inflight.command_id) - 1);
                            g_inflight.command_id[sizeof(g_inflight.command_id) - 1] = '\0';
                            strncpy(g_inflight.decision_id, decision.decision_id, sizeof(g_inflight.decision_id) - 1);
                            g_inflight.decision_id[sizeof(g_inflight.decision_id) - 1] = '\0';
                            g_inflight.target_l                                        = liters;
                            g_inflight.max_runtime_sec                                 = cmd.max_runtime_sec;
                            g_inflight.zone_id                                         = cmd.zone_id;
                            g_inflight.moisture_before                                 = filteredVwc;
                            LOG_INFO("DECISION", "IRRIGATE: %.1f L → cmd=%s | daily_used=%.1f L", liters,
                                     cmd.command_id, g_ledger.daily_total_l);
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
        uint8_t logSeverity = doIrrigate ? ERR_LEVEL_1_INFO
                                         : (decision.status_flag == IRRIGATION_BLOCKED_SAFETY ? ERR_LEVEL_2_OPERATIONAL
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
            payload.hasDecision  = true;  // always — decision_reason tells the story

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
