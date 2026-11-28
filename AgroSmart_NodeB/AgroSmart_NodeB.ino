#include <Arduino.h>
#include <SD.h>
#include <SPI.h>
#include <Wire.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <driver/gpio.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include "config.h"
#include "pins.h"
#include "queues.h"
#include "sync.h"
#include "sd_bus.h"
#include "config_manager.h"
#include "structs.h"
#include "tasks.h"
#include "cloud_task.h"
#include "environment_task.h"
#include "health_task.h"
#include "led_task.h"
#include "logger.h"

#ifdef DEVELOPMENT_MODE
#include "mock_task.h"
#endif

// ==========================================
// Global Object Definitions
// ==========================================
SemaphoreHandle_t spiMutex    = nullptr;
SemaphoreHandle_t i2c1Mutex   = nullptr;
SemaphoreHandle_t i2c0Mutex   = nullptr;
SemaphoreHandle_t piLinkMutex = nullptr;

SPIClass spiSD(HSPI);  // SD card bus — shared by setup() and vSdTask (see sd_bus.h)

QueueHandle_t sensorQueue        = nullptr;
QueueHandle_t commandQueue       = nullptr;
QueueHandle_t feedbackQueue      = nullptr;
QueueHandle_t logQueue           = nullptr;  // system logs → cloud
QueueHandle_t sdLogQueue         = nullptr;  // system logs → SD  (parallel copy)
QueueHandle_t heartbeatQueue     = nullptr;
QueueHandle_t cloudQueue         = nullptr;
QueueHandle_t sdQueue            = nullptr;  // SD archive — parallel to cloudQueue
QueueHandle_t irrigationLogQueue = nullptr;  // Node C ACKs → /IRRIGATION CSV
QueueHandle_t cloudEventQueue    = nullptr;  // irrigation cycles (ordered vs delivered) → cloud

TaskHandle_t g_taskHandles[HTASK_COUNT] = {nullptr};

FarmProfile activeProfile;

// ==========================================
// Default farm profile (fallback when SD is absent or config file missing)
// ==========================================
static void loadDefaultProfile(FarmProfile *p)
{
    memset(p, 0, sizeof(FarmProfile));
    p->profile_version       = 1;
    p->farm_id               = 1;
    p->field_id              = 1;
    p->field_area_m2         = 1200.0f;
    p->crop_id               = CROP_VEGETABLE;
    p->growth_stage          = STAGE_MID_SEASON;
    p->root_depth_m          = 0.4f;
    p->field_capacity_vwc    = 32.0f;
    p->wilting_point_vwc     = 14.0f;
    p->mad_percent           = 50.0f;
    p->irrigation_efficiency = 82.0f;
    p->max_daily_l           = 6000.0f;
    p->max_dose_l            = 2000.0f;
    p->rain_lock_mm          = 5.0f;
#ifdef DEVELOPMENT_MODE
    p->stab_delay_min = 0;  // no stabilization wait in simulation
#else
    p->stab_delay_min = 90;  // 90-minute post-irrigation wait (production)
#endif
    p->default_zone_id = 1;
}

// ==========================================
// Start-up helpers
// ==========================================
static uint8_t g_tasksStarted = 0;
static uint8_t g_tasksFailed  = 0;

// Create a pinned task and remember whether it worked. A task that can not be created (out of heap)
// must be visible on the serial monitor, not silently missing.
static void startTask(TaskFunction_t fn, const char *name, uint32_t stackBytes, UBaseType_t priority,
                      TaskHandle_t *handle, BaseType_t core)
{
    if (xTaskCreatePinnedToCore(fn, name, stackBytes, NULL, priority, handle, core) == pdPASS) {
        g_tasksStarted++;
    } else {
        g_tasksFailed++;
        LOG_ERROR("SETUP", "Task %s could not be created (stack %lu B, free heap %lu B)", name,
                  (unsigned long)stackBytes, (unsigned long)ESP.getFreeHeap());
    }
}

// True if a device acknowledges its address. Takes the bus lock because the report runs after the
// tasks have started (the LED task is already talking to the PCA9685 by then).
static bool i2cPresent(TwoWire &bus, uint8_t address)
{
    const bool bus0 = (&bus == &Wire);
    if (!(bus0 ? lockI2C0(200) : lockI2C1(200))) {
        return false;
    }
    bus.beginTransmission(address);
    const bool found = (bus.endTransmission() == 0);
    if (bus0) {
        unlockI2C0();
    } else {
        unlockI2C1();
    }
    return found;
}

static void logI2cDevice(TwoWire &bus, const char *busName, uint8_t address, const char *part)
{
    if (i2cPresent(bus, address)) {
        LOG_INFO("BOOT", "  %s 0x%02X %-22s found", busName, address, part);
    } else {
        LOG_WARN("BOOT", "  %s 0x%02X %-22s NOT FOUND", busName, address, part);
    }
}

// One block on the serial monitor that says what this boot is and which hardware answered.
static void logBootReport(bool sdMounted, bool profileFromSD)
{
    LOG_INFO("BOOT", "================ NODE B BOOT REPORT ================");
#ifdef DEVELOPMENT_MODE
    const char *mode = "BENCH (simulated Node A and Node C, no radio)";
#elif defined(SIMULATED_NODE_A)
    const char *mode = "PRODUCTION + SIMULATED NODE A (real radio and Node C)";
#else
    const char *mode = "PRODUCTION";
#endif
    LOG_INFO("BOOT", "Firmware %s | %s | link security %s", FIRMWARE_VERSION, mode,
             SRIJAN_ENABLED ? "SRIJAN on" : "off");
    LOG_INFO("BOOT", "Farm profile: %s | SD card: %s", profileFromSD ? "from SD card" : "built-in defaults",
             sdMounted ? "mounted" : "not mounted");
    logI2cDevice(Wire, "I2C-0", 0x76, "BMP280 pressure/temp");
    logI2cDevice(Wire, "I2C-0", 0x68, "DS3231 clock");
    logI2cDevice(Wire, "I2C-0", 0x57, "clock-module EEPROM");
    logI2cDevice(Wire1, "I2C-1", LED_PCA9685_ADDR, "PCA9685 LED driver");
    logI2cDevice(Wire1, "I2C-1", RAIN_I2C_ADDR, "SEN0575 rain gauge");
    LOG_INFO("BOOT", "Tasks: %u started, %u failed | free heap %lu B (lowest %lu B)", g_tasksStarted, g_tasksFailed,
             (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMinFreeHeap());
    if (g_tasksFailed != 0) {
        LOG_ERROR("BOOT", "Some tasks did not start. The system is NOT fully operational.");
    }

    // Memory budget: how full the firmware partition is, and how much contiguous heap a TLS upload can get.
    const esp_partition_t *app = esp_ota_get_running_partition();
    const uint32_t appBytes    = app ? app->size : 0;
    const uint32_t sketchBytes = ESP.getSketchSize();
    const uint32_t usedPercent = appBytes ? (sketchBytes * 100UL) / appBytes : 0;
    LOG_INFO("BOOT", "Flash: chip %lu KB | app partition %lu KB | firmware %lu KB (%lu%%)",
             (unsigned long)(ESP.getFlashChipSize() / 1024), (unsigned long)(appBytes / 1024),
             (unsigned long)(sketchBytes / 1024), (unsigned long)usedPercent);
    if (usedPercent >= FLASH_WARN_PERCENT) {
        LOG_WARN(
            "BOOT",
            "Firmware fills %lu%% of its partition. Choose a larger Tools > Partition Scheme before adding features.",
            (unsigned long)usedPercent);
    }
    LOG_INFO("BOOT", "Heap: free %lu B | largest block %lu B | lowest ever %lu B", (unsigned long)ESP.getFreeHeap(),
             (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT), (unsigned long)ESP.getMinFreeHeap());
    LOG_INFO("BOOT", "Missing parts are reported by their own task (LORA, ENV, SD, CLOUD) and by HEALTH.");
    LOG_INFO("BOOT", "=====================================================");
}

// ==========================================
// Setup
// ==========================================
void setup()
{
    Serial.begin(115200);
    while (!Serial && millis() < 3000);
    LOG_INFO("SYSTEM", "AgroSmart Node B Booting...");

    // ── 1. SPI Mutex ─────────────────────────────────────────────────────────
    spiMutex    = xSemaphoreCreateMutex();
    i2c1Mutex   = xSemaphoreCreateMutex();
    i2c0Mutex   = xSemaphoreCreateMutex();
    piLinkMutex = xSemaphoreCreateMutex();
    if (spiMutex == nullptr || i2c1Mutex == nullptr || i2c0Mutex == nullptr || piLinkMutex == nullptr) {
        LOG_ERROR("SYSTEM", "CRITICAL: Mutex Init Failed");
        while (1) {
            delay(1000);
        }
    }

    // ── 1b. I2C buses — initialized ONCE, centrally, before any task starts.
    // Both health_task (bus probes) and led_task (PCA9685) depend on Wire1
    // being up regardless of whether vEnvironmentTask itself ever runs (it
    // doesn't in DEVELOPMENT_MODE) — this used to be environment_task's job
    // alone, which left Wire1 uninitialized whenever that task was skipped.
    Wire.begin(I2C0_SDA_PIN, I2C0_SCL_PIN);   // I2C-0: BMP280 + DS3231 RTC
    Wire1.begin(I2C1_SDA_PIN, I2C1_SCL_PIN);  // I2C-1: PCA9685 LEDs + SEN0575 rain gauge
    LOG_INFO("SETUP", "I2C-0 ready (SDA=21 SCL=22) | I2C-1 ready (SDA=%d SCL=%d)", I2C1_SDA_PIN, I2C1_SCL_PIN);

    // ── 2. Farm Profile — load from SD; fall back to built-in defaults ────────
    // SD.begin() runs here (before tasks start) so the profile is ready for
    // vDecisionTask without any task-ordering dependency.
    bool profileFromSD = false;
    bool sdMounted     = false;
    if (lockSPI(2000)) {
        // The card is wired to the dedicated HSPI bus (pins.h), NOT the default
        // SPI/VSPI bus used by the LoRa radio. Mount it through spiSD.
        spiSD.begin(SD_SCK_PIN, SD_MISO_PIN, SD_MOSI_PIN, SD_CS_PIN);
        if (SD.begin(SD_CS_PIN, spiSD)) {
            sdMounted = true;
            LOG_INFO("SETUP", "SD mounted on HSPI (SCK=%d MISO=%d MOSI=%d CS=%d)", SD_SCK_PIN, SD_MISO_PIN, SD_MOSI_PIN,
                     SD_CS_PIN);
            profileFromSD = loadProfileFromSD(&activeProfile);
        } else {
            LOG_WARN("SETUP",
                     "SD mount failed on HSPI (SCK=%d MISO=%d MOSI=%d CS=%d) — "
                     "check card and wiring.",
                     SD_SCK_PIN, SD_MISO_PIN, SD_MOSI_PIN, SD_CS_PIN);
        }
        unlockSPI();
    }

    if (!profileFromSD) {
        LOG_WARN("SETUP", "SD profile not available — using built-in defaults.");
        loadDefaultProfile(&activeProfile);
    }

    // ── 3. Queues ─────────────────────────────────────────────────────────────
    sensorQueue    = xQueueCreate(10, sizeof(MasterSensorRecord));
    commandQueue   = xQueueCreate(10, sizeof(NodeCCommand));
    feedbackQueue  = xQueueCreate(10, sizeof(NodeCFeedback));
    logQueue       = xQueueCreate(50, sizeof(SystemEventLog));
    sdLogQueue     = xQueueCreate(50, sizeof(SystemEventLog));
    heartbeatQueue = xQueueCreate(5, sizeof(NodeCHeartbeat));
    cloudQueue =
        xQueueCreate(50, sizeof(CloudPayload));  // 50 × ~200 B = 10 KB; covers ~25 h WiFi outage at 30-min poll
    sdQueue            = xQueueCreate(10, sizeof(CloudPayload));
    irrigationLogQueue = xQueueCreate(10, sizeof(IrrigationFeedbackLog));
    cloudEventQueue    = xQueueCreate(10, sizeof(CloudIrrigationEvent));

    if (!sensorQueue || !commandQueue || !feedbackQueue || !logQueue || !sdLogQueue || !heartbeatQueue || !cloudQueue ||
        !sdQueue || !irrigationLogQueue || !cloudEventQueue) {
        LOG_ERROR("SETUP", "CRITICAL: Queue Init Failed — insufficient heap");
        while (1) {
            delay(1000);
        }
    }

    // ── 3b. Pi Pico HMI link — UART2, opened before any task can dispatch a frame ──
    Serial2.begin(PILINK_BAUD, SERIAL_8N1, PILINK_RX_PIN, PILINK_TX_PIN);
    // Idle-high receive line: with no Pico attached (or while it boots) a floating input would pick up
    // noise that the UART reads as bytes. Only the pull is set, so the UART routing stays untouched.
    gpio_set_pull_mode((gpio_num_t)PILINK_RX_PIN, GPIO_PULLUP_ONLY);
    LOG_INFO("SETUP", "UART2 Pi Pico link ready — TX=GPIO%d RX=GPIO%d @ %d baud", PILINK_TX_PIN, PILINK_RX_PIN,
             PILINK_BAUD);
    dispatchConfigPacket(activeProfile);  // static farm profile — send once now

    // ── 4. Tasks ──────────────────────────────────────────────────────────────

    // Core 0 — non-deterministic networking tasks
    startTask(vCloudTask, "CloudTask", 8192, 1, &g_taskHandles[HTASK_CLOUD], 0);
    startTask(vHealthTask, "HealthTask", 6144, 1, NULL, 0);

    // Core 1 — deterministic sensor & control tasks
    startTask(vDecisionTask, "DecisionTask", 4096, 3, &g_taskHandles[HTASK_DEC], 1);
    startTask(vSdTask, "SdTask", 4096, 1, &g_taskHandles[HTASK_SD], 1);
    startTask(vLedTask, "LedTask", 3072, 1, &g_taskHandles[HTASK_LED], 1);

    // vUartTask only handles the Pi Pico's Serial2 command bytes (IRRIGATE_NOW/
    // EMERGENCY_STOP/STATUS_REQUEST) — it has no dependency on real Node A
    // hardware, so unlike vEnvironmentTask/vLoraTask it's safe and useful to
    // run in BOTH DEVELOPMENT_MODE and production. Without this, Pi Pico
    // telemetry still works (health_task/decision_task dispatch outbound
    // regardless) but its buttons silently do nothing during bench testing.
    startTask(vUartTask, "UartTask", 4096, 4, &g_taskHandles[HTASK_UART], 1);

#ifdef DEVELOPMENT_MODE
    // ── Hardware Simulation (replaces vLoraTask + vEnvironmentTask) ─────────
    startTask(vMockTask, "MockTask", 4096, 2, NULL, 1);
    LOG_WARN("SETUP", "*** DEVELOPMENT_MODE: MockTask running, LoRa/ENV disabled ***");
#else
    // ── Production Hardware Tasks ─────────────────────────────────────────────
    // vEnvironmentTask starts first — populates envMutex+envCache before
    // vLoraTask calls injectEnvironmentData().
    startTask(vEnvironmentTask, "EnvTask", 4096, 2, &g_taskHandles[HTASK_ENV], 1);
    startTask(vLoraTask, "LoRaTask", LORA_TASK_STACK_BYTES, 3, &g_taskHandles[HTASK_LORA], 1);
#endif

    logBootReport(sdMounted, profileFromSD);
    LOG_INFO("SETUP", "System initialized. FreeRTOS scheduler running.");
}

void loop()
{
    // All work is done in FreeRTOS tasks.
    vTaskDelete(NULL);
}
