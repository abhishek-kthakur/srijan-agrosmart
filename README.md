# AgroSmart

Closed-loop precision irrigation on three ESP32 nodes linked by 433 MHz LoRa. The decision is
made from measured soil moisture (FAO-56 soil-water balance), not from a timer, and the design
rule everywhere is **fail closed**: when something is wrong or unknown, the pump stays off.

```
 Node A  field sensor            Node B  gateway + decision engine         Node C  pump actuator
 RS-485 soil probe, GPS   LoRa   FreeRTOS, SD card, WiFi -> Supabase  LoRa  relays, flow meter,
 (sends a record / minute) --->  RTC, BMP280, rain gauge, Pi Pico HMI  <-->  current sensor, battery
```

## Repository layout

| Path | What it is |
|---|---|
| `AgroSmart_NodeA/` | Field node: soil probe over RS-485, GPS time and position, LoRa uplink |
| `AgroSmart_NodeB/` | Gateway: decision engine, irrigation ledger, LoRa, SD, cloud, health, status LEDs |
| `AgroSmart_PicoHMI/` | MicroPython for the Pi Pico touch display (separate processor) |
| `AgroSmart_NodeC/` | Actuator: pump and valve sequencing, fault detection, battery monitor |
| `AgroSmart_BringUp_NodeB/` | Stand-alone sketch that checks every Node B connection on first power-on |
| `libraries/AgroSmart_Common/` | Shared LoRa wire contract (enums, packed structs, frame layout), identical on every node |
| `libraries/SRIJAN_Security/` | AES-128-GCM link security (see its `docs/DESIGN.md`) and command freshness |
| `tests/` | Host (PC) unit tests: no hardware, no ESP32 toolchain needed |
| `tools/` | Build, lint, key-generation and header-sync scripts |
| `docs/` | `HARDWARE_WIRING.md` is current; the other notes are the early design history. `docs/cloud/` holds the Supabase schema |

`enums.h`, `structs.h` and `lora_protocol.h` (the radio wire contract) live once, in
`libraries/AgroSmart_Common/`, and all three nodes build against that copy. Keys are different: each node
keeps its own untracked `srijan_keys.h` holding only the links it takes part in.
`tools/check_shared_headers.py` fails if a node folder grows a shadowing copy.

## Everyday commands

```
python -I tests/run_tests.py              # all host tests (about a minute)
python -I tools/check_shared_headers.py   # no node may shadow the shared protocol headers
python -I tools/check_includes.py         # include graph: resolved, layered, no cycles, file map complete
python -I tools/lint_sources.py           # whitespace / line-ending hygiene (--fix repairs it)
python -I tools/build_all.py              # compile every firmware variant, print a size table
python -I tools/gen_srijan_keys.py        # create the per-node link keys (git-ignored)
```

Build prerequisites: the Arduino ESP32 core 3.3.x (`esp32:esp32:esp32`) and the libraries in the
sketchbook `libraries/` folder (LoRa, ArduinoJson, Adafruit BMP280 and BusIO, RTClib,
DFRobot_RainfallSensor and DFRobot_RTU, Adafruit INA219 for Node C). Credentials live in the
untracked `AgroSmart_NodeB/secrets.h` (copy `secrets.h.example`).

## Security (SRIJAN)

Link security is **off by default**: set `SRIJAN_ENABLED 1` in all three `config.h` files, run
`tools/gen_srijan_keys.py`, and flash all three nodes together. With it off the nodes speak the
original CRC16 frames. The design, threat model and the rule for erasing flash are in
`libraries/SRIJAN_Security/docs/DESIGN.md`. Commands also carry a freshness token (issued by Node C
in every heartbeat) so a recorded command cannot be replayed later, with or without SRIJAN.

## Hardware

Pin map, power plan, per-part notes and the first-power-on checklist:
`docs/HARDWARE_WIRING.md`. On the first power-on, flash
`AgroSmart_BringUp_NodeB` instead of the Node B firmware: it prints PASS / WARN / FAIL for every
connection and lights the five status LEDs one at a time so you can check their wiring and polarity.

## Conventions

* Pure logic lives in modules with no Arduino includes (`irrigation_ledger`, `ack_tracker`,
  `manual_stop`, `led_logic`, `idle_guard`, `srijan`, `srijan_challenge`, `cloud_http`), each with a
  host test, so a rule can be checked without a board. Task files only gather inputs and drive hardware.
* Conventional Commits (`feat(nodeB): ...`, `fix(nodeC): ...`); one logical change per commit.
* Every safety limit is enforced on the node that owns the hardware, never trusted from the network.

## Status

The firmware compiles for all variants and the host tests pass. Nothing has run on hardware yet:
the first bring-up is the next step. Known gaps and lab-only tasks (encrypted NVS and flash
encryption for the keys, bench-tuning the Node C idle-guard thresholds) are tracked in the commit
history and the notes above.
