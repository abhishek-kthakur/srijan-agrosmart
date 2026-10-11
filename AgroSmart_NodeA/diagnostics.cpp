#include <Arduino.h>
#include <Preferences.h>
#include <esp_system.h>
#include "diagnostics.h"

// NVS namespace "nodea_diag": keys "reboot_cnt" (uint32) / "last_reason" (uint8).
static Preferences diagNvs;
static uint32_t rebootCount         = 0;
static uint8_t  lastResetReasonCode = 0;

static const char *resetReasonName(esp_reset_reason_t r)
{
    switch (r) {
        case ESP_RST_POWERON:   return "POWERON";
        case ESP_RST_EXT:       return "EXTERNAL_PIN";
        case ESP_RST_SW:        return "SOFTWARE";
        case ESP_RST_PANIC:     return "PANIC (exception/abort)";
        case ESP_RST_INT_WDT:   return "INTERRUPT_WATCHDOG";
        case ESP_RST_TASK_WDT:  return "TASK_WATCHDOG";
        case ESP_RST_WDT:       return "OTHER_WATCHDOG";
        case ESP_RST_DEEPSLEEP: return "DEEPSLEEP_WAKE";
        case ESP_RST_BROWNOUT:  return "BROWNOUT (supply sag)";
        case ESP_RST_SDIO:      return "SDIO";
        default:                return "UNKNOWN";
    }
}

void initDiagnostics()
{
    esp_reset_reason_t reason = esp_reset_reason();
    lastResetReasonCode = (uint8_t)reason;

    if (diagNvs.begin("nodea_diag", false)) {
        rebootCount = diagNvs.getUInt("reboot_cnt", 0) + 1;
        diagNvs.putUInt("reboot_cnt", rebootCount);
        diagNvs.putUChar("last_reason", lastResetReasonCode);
        diagNvs.end();
    } else {
        Serial.println("[DIAG]  WARN: NVS unavailable - reboot counter not persisted");
    }

    Serial.printf("[DIAG]  Boot #%lu | reset reason: %s (0x%02X)\n",
                  (unsigned long)rebootCount, resetReasonName(reason), lastResetReasonCode);

    if (reason == ESP_RST_TASK_WDT || reason == ESP_RST_INT_WDT || reason == ESP_RST_WDT) {
        Serial.println("[DIAG]  *** Previous run was ended by a watchdog - the loop froze. "
                       "Investigate if this repeats. ***");
    } else if (reason == ESP_RST_BROWNOUT) {
        Serial.println("[DIAG]  *** Previous run was a brownout - supply sagged. Check the "
                       "power source / solar charging if this repeats. ***");
    } else if (reason == ESP_RST_PANIC) {
        Serial.println("[DIAG]  *** Previous run ended in a firmware panic/exception. ***");
    }
}

uint32_t getRebootCount()         { return rebootCount; }
uint8_t  getLastResetReasonCode() { return lastResetReasonCode; }
