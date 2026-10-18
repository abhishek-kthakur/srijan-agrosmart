# Node B - bench test with only an ESP32

What to expect on the serial monitor when the ESP32 is plugged in **alone** (no LoRa module, SD card,
sensors or LED driver). Use it to check that the firmware boots, runs every task and reports missing
parts clearly, without resetting itself.

## Setup

* Arduino IDE: board **ESP32 Dev Module**, sketch folder `AgroSmart_NodeB`, serial monitor **115200 baud**.
* Local credentials: copy `secrets.h.example` to `secrets.h` (placeholder WiFi is fine for this test).
  `srijan_keys.h` is only needed when `SRIJAN_ENABLED` is 1.
* The libraries folder must be the repository `libraries/` folder (it holds `AgroSmart_Common` and
  `SRIJAN_Security`).

## Test 1 - production firmware on a bare board

Flash as is. Within a few seconds you should see, in this order:

1. `AgroSmart Node B Booting...`
2. `SD mount failed on HSPI ...` then `SD profile not available - using built-in defaults.`
3. The **NODE B BOOT REPORT** block:
   * `Firmware 1.0.0 | PRODUCTION | link security off`
   * `Farm profile: built-in defaults | SD card: not mounted`
   * five I2C lines, all `NOT FOUND` (BMP280 0x76, DS3231 0x68, EEPROM 0x57, PCA9685 0x40, SEN0575 0x1D)
   * `Tasks: 8 started, 0 failed` (Cloud, Health, Decision, SD, LED, UART, Environment, LoRa; bench mode
     starts 7 because the simulator replaces Environment and LoRa)
4. Per-task warnings for the missing parts: `LORA ... LoRa.begin() failed. Check SPI wiring.` (the LoRa
   task then stops, which is intended), `ENV ... BMP280 not found`, `DS3231 not found`,
   `SEN0575 not found`, and `CLOUD ... WiFi failed at boot - will retry in loop.`

**Pass:** the board keeps running, prints the warnings above, and `HEALTH` lines keep appearing.
**Fail:** the board resets (the boot banner appears again by itself), a `Guru Meditation` / `abort()`
message, `Tasks: ... N failed` with N above 0, or `CRITICAL: ... Init Failed`.

A `REBOOT_WATCHDOG` or `REBOOT_HEAP` entry means the health monitor restarted the board; copy the lines
above it.

## Test 2 - simulation (bench) mode, whole pipeline on one ESP32

Bench mode replaces Node A and Node C with simulators, so you can watch a full decision cycle without
radios or sensors.

1. In `config.h` remove the `//` before `#define DEVELOPMENT_MODE` (put it back afterwards; production
   firmware must never ship with it). The same build is compiled by `tools/build_all.py` as `NodeB-BENCH`.
2. Flash. The report line now reads `BENCH (simulated Node A and Node C, no radio)`, and
   `MockTask running, LoRa/ENV disabled` is logged.
3. The simulator injects a dry-soil record every minute. Expect, in each cycle: the decision engine
   computes a deficit, queues an irrigation command, the simulator "runs the pump" for about 2 s and
   returns an acknowledgement, and the cycle is logged. Cloud lines (`CLOUD ... FAILED / retrying`) are
   normal with placeholder WiFi credentials, because nothing can be uploaded.
4. To test the "do not irrigate" gates, change `MOCK_SCENARIO` in `mock_task.cpp` to
   `MOCK_SCENARIO_RAIN_LOCK` or `MOCK_SCENARIO_SENSOR_FAULT`, reflash, and check the decision reason in the
   log (`RAIN_LOCK`, `SENSOR_FAULT`) and that no command is queued.

## What this test does not prove

Radio range, real sensor values, the SD card, LED colours, the Pico display link and the cloud upload all
need their hardware (see `HARDWARE_WIRING.md` and the bring-up sketch `AgroSmart_BringUp_NodeB`).
