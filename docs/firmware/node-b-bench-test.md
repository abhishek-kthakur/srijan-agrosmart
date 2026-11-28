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
4. Warnings from the tasks whose parts are missing (this is the real output of a bare board):
   * `SD ... Card not detected. Retrying every 5 s...`
   * `ENV ... DS3231 not found`, `BMP280 not found at 0x76`, `SEN0575 not found`, then
     `Sensor Boot Summary: RTC:OFFLINE BMP280:OFFLINE Rain:OFFLINE`
   * `LORA ... LoRa.begin() failed (attempt 1). Check the SPI wiring ... Retrying every 10 s.` The task
     keeps retrying (one repeat about a minute) so that a late-connected or loose radio recovers by itself.
   * `LED ... PCA9685 not found (attempt 1) - retrying every 5 s`, repeated about once a minute.
   * `CLOUD ... Starting WiFi...`, then `WiFi failed at boot`, then `WiFi dropped. Reconnecting...` and
     `WiFi still down.` alternating every few seconds while there is no network.
   * `UART ... Pi Pico link: N unexpected bytes ignored ...` is possible if the Pico RX pin picks up noise;
     it is summarised every 10 s. It disappears when the Pico is connected.
5. About 60 s after boot, one `Stack Watermarks (60 s audit)` block listing the free stack of each task.

**Pass:** the board keeps running past 3 minutes without resetting, `HEALTH` keeps working, and no
`Task ... stale` or `REBOOT_WATCHDOG` message appears.
**Fail:** the board resets by itself (the boot banner appears again), a `Guru Meditation` / `abort()`
message, `Tasks: ... N failed` with N above 0, `CRITICAL: ... Init Failed`, or a stack audit line showing
`0 bytes free` for a task that is running.

## Test 2 - simulation (bench) mode, whole pipeline on one ESP32

Bench mode replaces Node A and Node C with simulators, so you can watch a full decision cycle without
radios or sensors.

1. In `config.h` remove the `//` before `#define DEVELOPMENT_MODE` (put it back afterwards; production
   firmware must never ship with it). The same build is compiled by `tools/build_all.py` as `NodeB-BENCH`.
2. Flash. The report line now reads `BENCH (simulated Node A and Node C, no radio)`, and
   `MockTask running, LoRa/ENV disabled` is logged.
   In the stack audit at 60 s, `LORA` and `ENV` read `not running in this build` (the simulator replaces them).
3. The simulator injects a dry-soil record every minute. Expect, in each cycle: the decision engine
   computes a deficit, queues an irrigation command, the simulator "runs the pump" for about 2 s and
   returns an acknowledgement, and the cycle is logged. Cloud lines (`CLOUD ... FAILED / retrying`) are
   normal with placeholder WiFi credentials, because nothing can be uploaded.
4. To test the "do not irrigate" gates, change `MOCK_SCENARIO` in `mock_task.cpp` to
   `MOCK_SCENARIO_RAIN_LOCK` or `MOCK_SCENARIO_SENSOR_FAULT`, reflash, and check the decision reason in the
   log (`RAIN_LOCK`, `SENSOR_FAULT`) and that no command is queued.

## What this test does not prove

Radio range, real sensor values, the SD card, LED colours, the Pico display link and the cloud upload all
need their hardware (see `docs/hardware/system-wiring.md` and the bring-up sketch `AgroSmart_BringUp_NodeB`).
