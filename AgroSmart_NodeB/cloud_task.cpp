/**
 * @file    cloud_task.cpp
 * @brief   AgroSmart Node B - FreeRTOS cloud upload task
 *
 * Uploads to the Supabase REST API (schema: docs/cloud/srijan_supabase.md):
 *   sensor_records, irrigation_decisions   one CloudPayload per cycle, FK-ordered
 *   irrigation_events                      one row per physical pump cycle
 *   system_logs                            every logged event
 *   node_health                            a fleet snapshot every NODE_HEALTH_PERIOD_MS
 *
 * Invariants:
 *   1. FK ORDER   - sensor_records POSTed and confirmed before irrigation_decisions, and an
 *                   irrigation_event only once every queued decision has been uploaded.
 *   2. NON-BLOCK  - WiFi loss triggers reconnect + vTaskDelay, never a spin-loop.
 *   3. MEMORY     - all JSON is serialised into stack char[] buffers, never a heap String.
 *   4. RETRY      - a payload stays on its queue until the server confirms it, or rejects it for
 *                   good (cloud_http.h decides which): one bad record can not block the rest.
 *   5. IDEMPOTENT - "Prefer: resolution=ignore-duplicates" makes a retry after a lost reply safe.
 *   6. LOG DRAIN  - capped at LOG_DRAIN_PER_CYCLE entries per loop so cloudQueue is not starved.
 */

#include "cloud_task.h"
#include "logger.h"
#include "config.h"
#include "structs.h"
#include "queues.h"
#include "config_manager.h"
#include "health_task.h"
#include "cloud_http.h"
#include "cloud_types.h"

#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <math.h>

// ─────────────────────────────────────────────────────────────────────────────
// Timing and limits (override in config.h if needed)
// ─────────────────────────────────────────────────────────────────────────────
#ifndef CLOUD_TASK_PERIOD_MS
#define CLOUD_TASK_PERIOD_MS 5000UL
#endif

#ifndef WIFI_RECONNECT_PERIOD_MS
#define WIFI_RECONNECT_PERIOD_MS 10000UL
#endif

#ifndef HTTP_TIMEOUT_MS
#define HTTP_TIMEOUT_MS 8000
#endif

// system_logs entries drained per cycle: a burst of events (50 x 8 s = 400 s otherwise) must not
// keep cloudQueue waiting.
#ifndef LOG_DRAIN_PER_CYCLE
#define LOG_DRAIN_PER_CYCLE 5
#endif

// A foreign-key rejection (a referenced row, e.g. the farm profile, is missing in the database)
// is retried this many cycles, then the record is dropped with a critical log entry.
#ifndef CLOUD_FK_RETRY_LIMIT
#define CLOUD_FK_RETRY_LIMIT 12
#endif

// Fleet snapshot period. The first one is sent as soon as WiFi is up.
#ifndef NODE_HEALTH_PERIOD_MS
#define NODE_HEALTH_PERIOD_MS 600000UL
#endif

#define CLOUD_FARM_ID   "FARM_001"
#define CLOUD_NODE_A_ID "NODE_A_01"
#define CLOUD_NODE_C_ID "NODE_C_01"

// ─────────────────────────────────────────────────────────────────────────────
// Supabase REST endpoints. SUPABASE_URL already ends with "/rest/v1/".
// ─────────────────────────────────────────────────────────────────────────────
#define EP_SENSOR_RECORDS       "sensor_records"
#define EP_IRRIGATION_DECISIONS "irrigation_decisions"
#define EP_IRRIGATION_EVENTS    "irrigation_events"
#define EP_SYSTEM_LOGS          "system_logs"
#define EP_NODE_HEALTH          "node_health"

// Name of the irrigation_decisions column that holds gross_required_l. The repo schema file says
// "gross_required_l" but this firmware has always sent "gross_required_1"; verify against the live
// table and override in config.h if it differs.
#ifndef CLOUD_COL_GROSS_REQUIRED
#define CLOUD_COL_GROSS_REQUIRED "gross_required_1"
#endif

// Shared WiFi state - health_task reads this instead of calling WiFi.status() from another
// context while cloud_task may be inside WiFi.begin().
volatile bool g_wifiConnected = false;

// ─────────────────────────────────────────────────────────────────────────────
// Forward declarations
// ─────────────────────────────────────────────────────────────────────────────
static bool ensureWiFi(void);
static int postJson(const char *endpoint, const char *body, char *resp, size_t respCap);
static CloudVerdict postAndClassify(const char *endpoint, const char *body);
static CloudVerdict uploadSensorRecord(const MasterSensorRecord &rec);
static CloudVerdict uploadIrrigationDecision(const IrrigationDecision &dec);
static CloudVerdict uploadIrrigationEvent(const CloudIrrigationEvent &ev);
static CloudVerdict uploadSystemLog(const SystemEventLog &log);
static bool uploadNodeHealth(void);

// ─────────────────────────────────────────────────────────────────────────────
// Verdict bookkeeping
// ─────────────────────────────────────────────────────────────────────────────
static void cloudCriticalLog(const char *msg)
{
    SystemEventLog entry;
    memset(&entry, 0, sizeof(entry));
    entry.severity     = ERR_LEVEL_3_CRITICAL;
    entry.boot_time_ms = (uint32_t)millis();
    strncpy(entry.source, "CLOUD_TASK", sizeof(entry.source) - 1);
    strncpy(entry.message, msg, sizeof(entry.message) - 1);
    pushLog(entry);
}

// A missing referenced row is retried a bounded number of times. `counter` belongs to one queue's
// head record; it resets whenever that record leaves the queue.
static CloudVerdict applyFkLimit(CloudVerdict v, uint8_t &counter, const char *what, const char *id)
{
    if (v != CLOUD_RETRY_FK) {
        if (v != CLOUD_RETRY) counter = 0;  // stored or dropped: the next record starts fresh
        return v;
    }
    if (++counter < CLOUD_FK_RETRY_LIMIT) return CLOUD_RETRY_FK;

    counter = 0;
    LOG_ERROR("CLOUD", "%s %s rejected: a referenced row is missing in the database - dropped", what, id);
    char msg[96];
    snprintf(msg, sizeof(msg), "Cloud dropped %s %.20s: missing FK row (is farm_profiles populated?)", what, id);
    cloudCriticalLog(msg);
    return CLOUD_DROP;
}

static bool leavesQueue(CloudVerdict v)
{
    return v != CLOUD_RETRY && v != CLOUD_RETRY_FK;
}

// ─────────────────────────────────────────────────────────────────────────────
// vCloudTask
// ─────────────────────────────────────────────────────────────────────────────
// Why a connection attempt failed, in words an operator can act on.
static const char *wifiFailReason(wl_status_t s)
{
    switch (s) {
        case WL_NO_SSID_AVAIL: return "network not found (hotspot off, 5 GHz only, or the name differs)";
        case WL_CONNECT_FAILED: return "network found but refused the connection (wrong password, or WPA3-only)";
        case WL_CONNECTION_LOST: return "connection lost";
        default: return "no answer from the network yet";
    }
}

// After a failed boot connection: list what the radio can see, so a wrong name or a 5 GHz-only
// hotspot shows up on the serial monitor at once. The ESP32 only sees 2.4 GHz networks.
static void logVisibleNetworks(void)
{
    // A scan can not run while the station is still trying to join a network (it returns
    // WIFI_SCAN_FAILED), so stop that attempt first; ensureWiFi() starts a fresh one afterwards.
    WiFi.disconnect();
    vTaskDelay(pdMS_TO_TICKS(200));
    const int n = WiFi.scanNetworks();
    if (n < 0) {
        LOG_WARN("CLOUD", "WiFi scan could not run (code %d).", n);
        return;
    }
    if (n == 0) {
        LOG_WARN("CLOUD", "WiFi scan: no 2.4 GHz network visible at all (antenna / module problem, or none in range).");
        return;
    }
    bool found = false;
    LOG_INFO("CLOUD", "WiFi scan: %d network(s) visible (looking for \"%s\"):", n, WIFI_SSID);
    for (int i = 0; i < n && i < 12; i++) {
        const bool match = (WiFi.SSID(i) == WIFI_SSID);
        found            = found || match;
        LOG_INFO("CLOUD", "  \"%s\"  %d dBm%s", WiFi.SSID(i).c_str(), (int)WiFi.RSSI(i), match ? "  <- this one" : "");
    }
    if (!found) {
        LOG_WARN("CLOUD", "\"%s\" is not among them: check the exact name (case, spaces) and that the hotspot is on 2.4 GHz.",
                 WIFI_SSID);
    }
    WiFi.scanDelete();
}

// ─────────────────────────────────────────────────────────────────────────────
void vCloudTask(void *pvParameters)
{
    (void)pvParameters;

    vTaskDelay(pdMS_TO_TICKS(2000));  // let the scheduler settle after boot

    LOG_INFO("CLOUD", "Starting WiFi...");
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASS);

    int attempts = 0;
    while (WiFi.status() != WL_CONNECTED && attempts < 15) {
        delay(500);
        attempts++;
    }
    if (WiFi.status() == WL_CONNECTED) {
        LOG_INFO("CLOUD", "WiFi connected. IP: %s", WiFi.localIP().toString().c_str());
    } else {
        LOG_ERROR("CLOUD", "WiFi failed at boot (%s) - will retry in loop.", wifiFailReason(WiFi.status()));
        logVisibleNetworks();
    }

    uint8_t payloadFkRetries  = 0;
    uint8_t eventFkRetries    = 0;
    uint32_t lastHealthPostMs = 0;
    bool healthPostedOnce     = false;

    for (;;) {
        healthPing(HTASK_CLOUD);

        // 1. WiFi
        if (!ensureWiFi()) {
            vTaskDelay(pdMS_TO_TICKS(WIFI_RECONNECT_PERIOD_MS));
            continue;
        }

        // 2. system_logs, capped per loop
        {
            SystemEventLog logEntry;
            int drained = 0;
            while (drained < LOG_DRAIN_PER_CYCLE && logQueue != nullptr &&
                   xQueueReceive(logQueue, &logEntry, 0) == pdTRUE) {
                if (uploadSystemLog(logEntry) != CLOUD_DONE) {
                    LOG_WARN("CLOUD", "system_log POST failed (discarded).");
                }
                drained++;
            }
        }

        // 3. One CloudPayload per cycle: sensor row first (FK anchor), then its decision row
        {
            CloudPayload payload;
            if (cloudQueue != nullptr && xQueuePeek(cloudQueue, &payload, 0) == pdTRUE) {
                CloudVerdict v       = uploadSensorRecord(payload.sensorRecord);
                const char *idForLog = payload.sensorRecord.record_id;

                if (v == CLOUD_RETRY || v == CLOUD_RETRY_FK) {
                    LOG_ERROR("CLOUD", "sensor_records FAILED (id=%s) - retrying next cycle.", idForLog);
                } else if (v == CLOUD_DROP) {
                    // Rejected for good; its decision row would violate the FK anyway.
                    LOG_ERROR("CLOUD", "sensor_records REJECTED by server (id=%s) - payload dropped.", idForLog);
                } else if (payload.hasDecision) {
                    v        = uploadIrrigationDecision(payload.decision);
                    idForLog = payload.decision.decision_id;
                    if (v == CLOUD_RETRY || v == CLOUD_RETRY_FK) {
                        LOG_ERROR("CLOUD", "irrigation_decisions FAILED (id=%s) - retrying.", idForLog);
                    } else if (v == CLOUD_DROP) {
                        LOG_ERROR("CLOUD", "irrigation_decisions REJECTED by server (id=%s) - payload dropped.",
                                  idForLog);
                    }
                }

                v = applyFkLimit(v, payloadFkRetries, "payload", idForLog);
                if (leavesQueue(v)) {
                    // Stored, or permanently rejected: either way it leaves the queue so one bad
                    // record can not block everything behind it.
                    if (xQueueReceive(cloudQueue, &payload, 0) != pdTRUE) {
                        LOG_ERROR("CLOUD", "cloudQueue dequeue unexpectedly failed.");
                    } else if (v == CLOUD_DONE) {
                        LOG_INFO("CLOUD", "Payload uploaded and dequeued.");
                    }
                }
            }
        }

        // 4. Irrigation events: only once every queued decision row is in the database, because
        //    irrigation_events.decision_id is a foreign key to irrigation_decisions.
        if (cloudEventQueue != nullptr && (cloudQueue == nullptr || uxQueueMessagesWaiting(cloudQueue) == 0)) {
            CloudIrrigationEvent ev;
            if (xQueuePeek(cloudEventQueue, &ev, 0) == pdTRUE) {
                CloudVerdict v = applyFkLimit(uploadIrrigationEvent(ev), eventFkRetries, "event", ev.event_id);
                if (v == CLOUD_RETRY || v == CLOUD_RETRY_FK) {
                    LOG_ERROR("CLOUD", "irrigation_events FAILED (id=%s) - retrying.", ev.event_id);
                } else {
                    if (v == CLOUD_DROP)
                        LOG_ERROR("CLOUD", "irrigation_events REJECTED (id=%s) - dropped.", ev.event_id);
                    xQueueReceive(cloudEventQueue, &ev, 0);
                    if (v == CLOUD_DONE) LOG_INFO("CLOUD", "Irrigation event %s uploaded.", ev.event_id);
                }
            }
        }

        // 5. Fleet health snapshot. A missed one is simply replaced by the next; no retry queue.
        {
            const uint32_t now = (uint32_t)millis();
            if (!healthPostedOnce || (now - lastHealthPostMs) >= NODE_HEALTH_PERIOD_MS) {
                healthPostedOnce = true;
                lastHealthPostMs = now;
                if (!uploadNodeHealth()) LOG_WARN("CLOUD", "node_health snapshot not stored (will retry next period).");
            }
        }

        vTaskDelay(pdMS_TO_TICKS(CLOUD_TASK_PERIOD_MS));
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// ensureWiFi
// ─────────────────────────────────────────────────────────────────────────────
static uint32_t g_wifiFailures = 0;  // consecutive failed reconnects, for quieter logging

static bool ensureWiFi(void)
{
    if (WiFi.status() == WL_CONNECTED) {
        g_wifiConnected = true;
        return true;
    }
    g_wifiConnected = false;
    if (g_wifiFailures == 0) {
        LOG_WARN("CLOUD", "WiFi not connected. Reconnecting...");
    }
    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASS);

    int attempts = 0;
    while (WiFi.status() != WL_CONNECTED && attempts < 10) {
        delay(500);
        attempts++;
    }

    if (WiFi.status() == WL_CONNECTED) {
        LOG_INFO("CLOUD", "WiFi connected after %lu failed attempts. IP: %s", (unsigned long)g_wifiFailures,
                 WiFi.localIP().toString().c_str());
        g_wifiFailures  = 0;
        g_wifiConnected = true;
        return true;
    }
    g_wifiFailures++;
    // First failure, then about once a minute: a network that is simply absent must not bury other messages.
    if (g_wifiFailures == 1 || g_wifiFailures % WIFI_FAIL_LOG_EVERY == 0) {
        LOG_ERROR("CLOUD", "WiFi still down (%lu failed attempts): %s. Network \"%s\" in secrets.h.",
                  (unsigned long)g_wifiFailures, wifiFailReason(WiFi.status()), WIFI_SSID);
    }
    return false;
}

// ─────────────────────────────────────────────────────────────────────────────
// postJson
// All callers pass a stack char[] (no heap allocation). url[] is 192 bytes: SUPABASE_URL (<= 80) +
// endpoint (<= 25) + NUL leaves a wide margin. Returns the HTTP status (negative = library error).
// For status 409 the start of the response body is copied into `resp`: only the body can tell
// "already stored" (23505) from "a referenced row is missing" (23503).
// ─────────────────────────────────────────────────────────────────────────────
static int postJson(const char *endpoint, const char *body, char *resp, size_t respCap)
{
    HTTPClient http;

    char url[192];
    snprintf(url, sizeof(url), "%s%s", SUPABASE_URL, endpoint);

    http.begin(url);
    http.setTimeout(HTTP_TIMEOUT_MS);
    http.addHeader("Content-Type", "application/json");
    http.addHeader("apikey", SUPABASE_ANON_KEY);
    http.addHeader("Authorization", "Bearer " SUPABASE_ANON_KEY);
    http.addHeader("Prefer", "return=minimal,resolution=ignore-duplicates");

    int code = http.POST((uint8_t *)body, strlen(body));

    if (resp != nullptr && respCap > 0) {
        resp[0] = '\0';
        if (code == 409) {
            const int len      = http.getSize();  // -1 if the length is not announced
            WiFiClient *stream = http.getStreamPtr();
            if (stream != nullptr && len > 0) {
                const size_t want = ((size_t)len < respCap - 1) ? (size_t)len : respCap - 1;
                const size_t got  = stream->readBytes(resp, want);  // bounded: never waits for more than `len`
                resp[got]         = '\0';
            }
        }
    }

    if (code < 0) {
        LOG_ERROR("CLOUD", "HTTP error on /%s: %s", endpoint, http.errorToString(code).c_str());
    } else {
        LOG_DEBUG("CLOUD", "POST /%s -> %d", endpoint, code);
    }

    http.end();
    return code;
}

static CloudVerdict postAndClassify(const char *endpoint, const char *body)
{
    char resp[160];
    const int code = postJson(endpoint, body, resp, sizeof(resp));
    return cloud_classify(code, resp);
}

// Add a float only if it is a real number: NaN/inf would otherwise become a JSON null, which a
// NOT NULL column rejects and a nullable one records as "unknown" (the intended meaning is the same).
template <typename T> static void setFloat(T &obj, const char *key, float v)
{
    if (!isnan(v) && !isinf(v)) obj[key] = v;
}

// ─────────────────────────────────────────────────────────────────────────────
// sensor_records: 19 fields, StaticJsonDocument<1024>
// ─────────────────────────────────────────────────────────────────────────────
static CloudVerdict uploadSensorRecord(const MasterSensorRecord &rec)
{
    StaticJsonDocument<1024> doc;

    doc["record_id"]       = rec.record_id;
    doc["farm_id"]         = CLOUD_FARM_ID;
    doc["node_id"]         = NODE_ID;
    doc["timestamp_epoch"] = rec.timestamp_epoch;

    doc["vwc_percent"] = rec.vwc_percent;
    doc["soil_temp"]   = rec.soil_temp;
    doc["ec"]          = rec.ec;
    doc["ph"]          = rec.ph;
    doc["nitrogen"]    = rec.nitrogen;
    doc["phosphorus"]  = rec.phosphorus;
    doc["potassium"]   = rec.potassium;

    doc["air_temp"] = rec.air_temp;
    doc["humidity"] = rec.humidity;
    doc["pressure"] = rec.pressure;
    doc["rainfall"] = rec.rainfall;

    doc["gps_valid"]   = rec.gps_valid;
    doc["latitude"]    = rec.latitude;
    doc["longitude"]   = rec.longitude;
    doc["health_flag"] = rec.health_flag;

    char body[1024];
    size_t written = serializeJson(doc, body, sizeof(body));
    if (written >= sizeof(body) - 1) {
        LOG_WARN("CLOUD", "sensor body truncated - increase body[] size.");
    }
    return postAndClassify(EP_SENSOR_RECORDS, body);
}

// ─────────────────────────────────────────────────────────────────────────────
// irrigation_decisions: 16 fields, StaticJsonDocument<768>
// ─────────────────────────────────────────────────────────────────────────────
static CloudVerdict uploadIrrigationDecision(const IrrigationDecision &dec)
{
    StaticJsonDocument<768> doc;

    doc["decision_id"]            = dec.decision_id;
    doc["record_id"]              = dec.record_id;  // FK -> sensor_records
    doc["farm_id"]                = CLOUD_FARM_ID;  // FK -> farm_profiles
    doc["node_id"]                = NODE_ID;
    doc["timestamp_epoch"]        = dec.timestamp_epoch;
    doc["boot_time_ms"]           = dec.boot_time_ms;
    doc["record_sequence"]        = dec.record_sequence;
    doc["timestamp_valid"]        = dec.timestamp_valid;
    doc["taw_mm"]                 = dec.taw_mm;
    doc["raw_mm"]                 = dec.raw_mm;
    doc["deficit_mm"]             = dec.deficit_mm;
    doc[CLOUD_COL_GROSS_REQUIRED] = dec.gross_required_l;  // see CLOUD_COL_GROSS_REQUIRED
    doc["vpd_kpa"]                = dec.vpd_kpa;
    doc["irrigation_required"]    = (bool)dec.irrigation_required;
    doc["decision_reason"]        = dec.decision_reason;
    doc["status_flag"]            = dec.status_flag;

    char body[768];
    size_t written = serializeJson(doc, body, sizeof(body));
    if (written >= sizeof(body) - 1) {
        LOG_WARN("CLOUD", "decision body truncated - increase body[] size.");
    }
    return postAndClassify(EP_IRRIGATION_DECISIONS, body);
}

// ─────────────────────────────────────────────────────────────────────────────
// irrigation_events: ordered vs delivered, one row per pump cycle
// ─────────────────────────────────────────────────────────────────────────────
static CloudVerdict uploadIrrigationEvent(const CloudIrrigationEvent &ev)
{
    StaticJsonDocument<768> doc;

    doc["event_id"] = ev.event_id;
    if (ev.decision_id[0] != '\0') doc["decision_id"] = ev.decision_id;  // FK, nullable
    doc["command_id"]      = ev.command_id;
    doc["farm_id"]         = CLOUD_FARM_ID;
    doc["node_id"]         = CLOUD_NODE_C_ID;
    doc["timestamp_epoch"] = ev.timestamp_epoch;

    setFloat(doc, "target_volume_l", ev.target_volume_l);
    doc["zone_id"] = ev.zone_id;
    if (ev.max_runtime_sec != 0) doc["max_runtime_sec"] = ev.max_runtime_sec;

    setFloat(doc, "delivered_volume_l", ev.delivered_volume_l);
    setFloat(doc, "flow_rate_lpm", ev.flow_rate_lpm);
    doc["runtime_sec"] = ev.runtime_sec;
    setFloat(doc, "battery_voltage", ev.battery_voltage);
    setFloat(doc, "moisture_before", ev.moisture_before);
    setFloat(doc, "moisture_after", ev.moisture_after);
    doc["status_flag"] = ev.status_flag;

    char body[768];
    size_t written = serializeJson(doc, body, sizeof(body));
    if (written >= sizeof(body) - 1) {
        LOG_WARN("CLOUD", "event body truncated - increase body[] size.");
    }
    return postAndClassify(EP_IRRIGATION_EVENTS, body);
}

// ─────────────────────────────────────────────────────────────────────────────
// system_logs: farm_id and node_id satisfy the NOT NULL constraints
// ─────────────────────────────────────────────────────────────────────────────
static CloudVerdict uploadSystemLog(const SystemEventLog &log)
{
    StaticJsonDocument<384> doc;

    doc["farm_id"]         = CLOUD_FARM_ID;
    doc["node_id"]         = NODE_ID;
    doc["timestamp_epoch"] = log.timestamp_epoch;
    doc["boot_time_ms"]    = log.boot_time_ms;
    doc["record_sequence"] = log.record_sequence;
    doc["severity"]        = log.severity;
    doc["source"]          = log.source;
    doc["message"]         = log.message;

    char body[384];
    size_t written = serializeJson(doc, body, sizeof(body));
    if (written >= sizeof(body) - 1) {
        LOG_WARN("CLOUD", "system_log body truncated - increase body[] size.");
    }
    return postAndClassify(EP_SYSTEM_LOGS, body);
}

// ─────────────────────────────────────────────────────────────────────────────
// node_health: one row per node per snapshot, posted as a single JSON array.
//   Node B  : heap, uptime, WiFi RSSI, last LoRa RSSI
//   Node C  : battery voltage and LoRa RSSI as heard by Node B (only once a heartbeat arrived)
//   Node A  : LoRa RSSI as heard by Node B (only once a packet arrived)
// Node B has no battery sensor of its own, so its battery_voltage is left out (the column is nullable).
// ─────────────────────────────────────────────────────────────────────────────
static bool uploadNodeHealth(void)
{
    const SystemHealthState h = getSystemHealth();

    uint8_t mac[6] = {0};
    WiFi.macAddress(mac);
    char macStr[18];
    snprintf(macStr, sizeof(macStr), "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    StaticJsonDocument<1024> doc;
    JsonArray rows = doc.to<JsonArray>();

    JsonObject b          = rows.add<JsonObject>();
    b["node_id"]          = NODE_ID;
    b["farm_id"]          = CLOUD_FARM_ID;
    b["role"]             = "DECISION";
    b["mac_address"]      = macStr;
    b["firmware_version"] = FIRMWARE_VERSION;
    b["free_heap_bytes"]  = h.heap_free_bytes;
    b["uptime_ms"]        = (uint64_t)h.uptime_s * 1000ULL;
    b["wifi_rssi"]        = h.wifi_rssi;

    if (h.nodec_seen) {
        JsonObject c         = rows.add<JsonObject>();
        c["node_id"]         = CLOUD_NODE_C_ID;
        c["farm_id"]         = CLOUD_FARM_ID;
        c["role"]            = "ACTUATOR";
        c["battery_voltage"] = h.nodec_battery_v;
        c["lora_rssi"]       = h.node_c_rssi_last;
    }
    if (h.node_a_last_seen_ms != 0) {
        JsonObject a   = rows.add<JsonObject>();
        a["node_id"]   = CLOUD_NODE_A_ID;
        a["farm_id"]   = CLOUD_FARM_ID;
        a["role"]      = "SENSOR";
        a["lora_rssi"] = h.node_a_rssi_last;
    }

    char body[1024];
    size_t written = serializeJson(doc, body, sizeof(body));
    if (written >= sizeof(body) - 1) {
        LOG_WARN("CLOUD", "node_health body truncated - increase body[] size.");
        return false;
    }
    return postAndClassify(EP_NODE_HEALTH, body) == CLOUD_DONE;
}
