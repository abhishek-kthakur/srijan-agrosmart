# Node B · Solar gateway and decision engine

The brain of the farm. It receives Node A's soil records, adds local weather, runs the safety checks and the FAO-56
soil-water balance, and sends irrigation commands to the water controller (Node C). Everything it sees and decides
is logged to the SD card, uploaded to the cloud and shown on the PRAGYA touch display and five status LEDs.

| Function | Hardware |
|---|---|
| Radio to Node A and Node C | SX1278 (Ra-02) LoRa, 433 MHz |
| Weather | BMP280 (air temperature, pressure), SEN0575 tipping-bucket rain gauge |
| Time, log | DS3231 real-time clock, micro-SD card |
| Status | PCA9685 driving five single-colour LEDs (Node B, fault, Node A, Node C, attention) |
| Operator display | Raspberry Pi Pico 2 W + 3.5" touch screen on UART2 (see `AgroSmart_PicoHMI`) |
| Cloud | WiFi to Supabase |
| | ESP32-WROOM-32 running FreeRTOS (8 tasks with watchdogs) |

## How a decision is made

Every soil record passes a chain of checks; the first one that fails decides, with a logged reason: sensor health,
Node C battery, Node C hardware, operator STOP, rain lock, settle time after watering, command in flight, fault
cool-down, daily water budget, soil deficit, fresh link to Node C. Only when all pass does it compute the dose and
issue the command. The full map of files and what each may depend on is in
[`docs/firmware/node-b-file-map.md`](../docs/firmware/node-b-file-map.md).

## Build and wire

* Arduino ESP32 core 3.3.x, board "ESP32 Dev Module"; or `python -I tools/build_all.py --only NodeB`.
* Copy `secrets.h.example` to `secrets.h` (WiFi and cloud credentials; never committed).
* Wiring, power and the LED table: [`docs/hardware/system-wiring.md`](../docs/hardware/system-wiring.md),
  [`docs/hardware/node-b-power.md`](../docs/hardware/node-b-power.md).
* First power-on: flash [`AgroSmart_BringUp_NodeB`](../AgroSmart_BringUp_NodeB/), which checks every connection and
  prints PASS / WARN / FAIL.

## Test modes (all off in a production build, set in `config.h`)

| Switch | What it does |
|---|---|
| `DEVELOPMENT_MODE` | Simulated Node A and Node C, no radio: the whole pipeline on one board |
| `SIMULATED_NODE_A` | Real radio and real Node C, simulated soil readings; Serial commands `vwc 30`, `send`, `stop`, `irrigate` |
