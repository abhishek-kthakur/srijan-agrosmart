<div align="center">

# 🌱 SRIJAN · AgroSmart

### An end-to-end smart agriculture system for small and large farms

Field sensors track **soil health, nutrients and weather**, an on-farm gateway turns the data into **decisions**,
and automated pump control **waters crops precisely**, with live farm insights **on-site and in the cloud**.

**Sense the farm → decide with an agronomic model → act precisely → prove it with measurements.**

[![firmware](https://github.com/abhishek-kthakur/srijan-agrosmart/actions/workflows/firmware.yml/badge.svg)](https://github.com/abhishek-kthakur/srijan-agrosmart/actions/workflows/firmware.yml)
[![host-tests](https://github.com/abhishek-kthakur/srijan-agrosmart/actions/workflows/host-tests.yml/badge.svg)](https://github.com/abhishek-kthakur/srijan-agrosmart/actions/workflows/host-tests.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

![ESP32](https://img.shields.io/badge/MCU-ESP32--WROOM--32-E7352C?logo=espressif&logoColor=white)
![FreeRTOS](https://img.shields.io/badge/RTOS-FreeRTOS-6BA539)
![LoRa](https://img.shields.io/badge/Radio-LoRa%20433%20MHz-0A7BBB)
![Security](https://img.shields.io/badge/Link-AES--128--GCM-8A2BE2)
![MicroPython](https://img.shields.io/badge/HMI-MicroPython%20%C2%B7%20Pico%202%20W-2B2728?logo=micropython)
![Cloud](https://img.shields.io/badge/Cloud-Supabase-3ECF8E?logo=supabase&logoColor=white)
![Tests](https://img.shields.io/badge/host%20tests-20%20programs-brightgreen)
![Model](https://img.shields.io/badge/agronomy-FAO--56%20water%20balance-F4A300)

[Architecture](#-system-architecture) ·
[How a decision is made](#-how-an-irrigation-decision-is-made) ·
[Safety](#%EF%B8%8F-safety-by-design-fail-closed) ·
[Operator display](#%EF%B8%8F-operator-display-pragya-hmi) ·
[Quick start](#-quick-start) ·
[Repository map](#%EF%B8%8F-repository-map)

</div>

---

## ✨ At a glance

| | |
|---|---|
| 🧪 **Soil & crop insight** | Every minute: soil **moisture, temperature, EC, pH and nitrogen · phosphorus · potassium**, plus **rain, air temperature and pressure** at the farm, logged to SD and the cloud for season-long records. Crop, growth stage and field data live in a per-farm **profile**. |
| 🌾 **Smart irrigation** | Irrigation is triggered by **measured soil moisture** against the crop's **FAO-56 soil-water balance** (TAW, RAW, MAD), never by a timer. Rain lock, daily water budget and a settle time after every watering. |
| 🏭 **Industrial IoT** | Three-node LoRa network with **ACK + retry**, a **replay-proof freshness token**, optional **AES-128-GCM** link security, an SD audit trail and cloud telemetry with fleet health. |
| ⚙️ **Embedded engineering** | FreeRTOS gateway with 8 tasks, task watchdogs, stack and heap budgets logged at runtime, pure-logic modules covered by **host unit tests**, pin maps guarded by tests. |
| 🔋 **Energy aware** | Battery voltage monitored on the pump node; irrigation is **gated below 11.2 V** so a weak battery never strands a half-open valve. Pump current measured on every run. |
| 🛡️ **Fail closed** | Any unknown or faulty state leaves the pump **off**. Every safety limit is enforced on the node that owns the hardware, never trusted from the network. |

---

## 🧭 System architecture

```mermaid
flowchart TB
    subgraph FIELD["🌾 Field"]
        direction LR
        A["<b>Node A</b><br/>Field sensor<br/><i>ESP32</i>"]
        P1(["7-in-1 soil probe<br/>moisture · temp · EC · pH · N·P·K"]) -- RS-485 / Modbus --> A
        G1(["GPS"]) -- UART --> A
    end

    subgraph GW["🧠 Gateway"]
        direction LR
        B["<b>Node B</b><br/>Decision engine<br/><i>ESP32 · FreeRTOS</i>"]
        E1(["BMP280 · rain gauge<br/>DS3231 RTC"]) -- I²C --> B
        B -- SPI --> SD[("SD card<br/>audit trail")]
        B -- I²C --> LED["5-lamp status panel"]
        B <-- UART --> H["<b>PRAGYA HMI</b><br/>Pico 2 W · 3.5″ touch"]
    end

    subgraph PUMP["💧 Pump house"]
        direction LR
        C["<b>Node C</b><br/>Actuator<br/><i>ESP32</i>"]
        C --> R["Relays → pump + valve"]
        F(["Flow meter"]) --> C
        I(["ACS712 pump current"]) --> C
        V(["INA219 battery"]) --> C
    end

    A -- "LoRa 433 MHz<br/>soil record / 60 s" --> B
    B -- "LoRa: irrigation command" --> C
    C -- "LoRa: ACK · result · heartbeat" --> B
    B -- "WiFi · HTTPS" --> CL[("☁️ Supabase<br/>cloud")]

    classDef node fill:#1f6feb,stroke:#0b3d91,color:#fff
    class A,B,C node
```

| Node | Role | Key hardware |
|---|---|---|
| **A** · field sensor | Reads the soil probe every 60 s and sends it by LoRa | ESP32, MAX485 + ZTS-3002 7-in-1 probe, GPS, SX1278 |
| **B** · gateway | Fuses soil + weather, runs the decision engine, logs, uploads, drives the HMI | ESP32, SX1278, SD, BMP280, SEN0575 rain gauge, DS3231, PCA9685 LEDs, Pico HMI |
| **C** · actuator | Opens the valve, runs the pump to a **measured volume**, reports the result | ESP32, SX1278, 2-ch opto relay, YF-S201 flow, ACS712, INA219 |

---

## 🔁 One irrigation, end to end

```mermaid
sequenceDiagram
    autonumber
    participant A as Node A<br/>field sensor
    participant B as Node B<br/>decision engine
    participant C as Node C<br/>pump
    participant H as HMI / Cloud

    loop every 60 s
        C-->>B: heartbeat (battery V, status, freshness token)
    end
    A->>B: soil record (moisture, temp, EC, pH, NPK, GPS)
    Note over B: + local air temp, pressure, rain<br/>→ safety gates → FAO-56 dose
    B->>H: sensor + decision frames
    B->>C: IRRIGATE n litres (zone, max runtime, token)
    C-->>B: ACK (accepted / busy / stale / invalid)
    Note over C: valve open → 1.5 s → pump on<br/>count flow pulses to n litres<br/>pump off → 2 s → valve closed
    C->>B: RESULT (delivered L, runtime, flow, status)
    B->>H: irrigation event (ordered vs delivered)
    Note over B: settle time before the next decision
```

No ACK? Node B re-sends the **same** frame (same sequence id, so Node C can recognise a retry) and reports the command as undelivered after the last attempt. A lost result starts a **fault cool-down** instead of a blind second watering.

---

## 🧮 How an irrigation decision is made

Every soil record passes a chain of gates. **The first gate that fails wins**, and the decision is logged with its reason code, so every "no" is explainable.

```mermaid
flowchart TD
    S([Soil record arrives]) --> H{Sensors healthy<br/>and in range?}
    H -- no --> X1[/"BLOCKED · sensor fault"/]
    H -- yes --> BAT{Node C battery<br/>≥ 11.2 V?}
    BAT -- no --> X2[/"BLOCKED · low battery"/]
    BAT -- yes --> HW{Node C hardware<br/>healthy?}
    HW -- no --> X3[/"BLOCKED · actuator fault"/]
    HW -- yes --> M{Operator<br/>STOP latched?}
    M -- yes --> X4[/"BLOCKED · manual stop"/]
    M -- no --> RAIN{Rained ≥ lock limit<br/>and soil at field capacity?}
    RAIN -- yes --> X5[/"RAIN LOCK"/]
    RAIN -- no --> STAB{Watered within<br/>the settle time?}
    STAB -- yes --> X6[/"WAIT · stabilising"/]
    STAB -- no --> FLY{Command already<br/>in flight?}
    FLY -- yes --> X7[/"IN PROGRESS"/]
    FLY -- no --> CD{Cool-down after<br/>a failed cycle?}
    CD -- yes --> X8[/"BLOCKED · cool-down"/]
    CD -- no --> DAY{Daily water<br/>budget left?}
    DAY -- no --> X9[/"DAILY LIMIT"/]
    DAY -- yes --> DEF{Deficit ≥ RAW + margin?}
    DEF -- no --> X10[/"NOT NEEDED"/]
    DEF -- yes --> LINK{Fresh Node C<br/>heartbeat?}
    LINK -- no --> X11[/"BLOCKED · no link"/]
    LINK -- yes --> DOSE["Dose = deficit ÷ efficiency × area<br/>capped by max dose, pump capacity, daily budget"]
    DOSE --> GO(["💧 IRRIGATE"])

    classDef stop fill:#f8d7da,stroke:#b02a37,color:#58151c
    classDef go fill:#d1e7dd,stroke:#146c43,color:#0a3622
    class X1,X2,X3,X4,X5,X6,X7,X8,X9,X10,X11 stop
    class GO go
```

<details>
<summary><b>📐 The agronomy behind it (FAO-56 soil-water balance)</b></summary>

| Symbol | Meaning | Formula |
|---|---|---|
| **TAW** | Total available water in the root zone (mm) | (FC − WP) × root depth |
| **RAW** | Readily available water: what the crop may use before stress (mm) | TAW × MAD |
| **Deficit** | Water missing to bring the root zone back to field capacity (mm) | (FC − θ) × root depth |
| **Dose** | Litres to apply | deficit ÷ efficiency × field area |

FC = field capacity, WP = wilting point, θ = measured volumetric water content, MAD = management-allowed depletion.
All parameters come from the **farm profile** (`/CONFIG/farm_profile.json` on Node B's SD card), so one firmware serves any crop and field.

Example with the default profile (FC 32 %, WP 14 %, MAD 50 %, root 0.4 m): TAW = 72 mm, RAW = 36 mm, irrigation starts when the deficit passes 38 mm, i.e. below about **22.5 % soil moisture**.

</details>

---

## 🛡️ Safety by design: fail closed

```mermaid
stateDiagram-v2
    direction TB
    [*] --> IDLE: boot · both relays forced OFF<br/>before the pins become outputs
    IDLE --> VALVE_OPENING: valid command<br/>(token fresh, volume and runtime clamped)
    VALVE_OPENING --> PUMP_RUNNING: 1.5 s · line pre-charged
    PUMP_RUNNING --> VALVE_CLOSING: target litres reached
    PUMP_RUNNING --> VALVE_CLOSING: ⚠ no flow · dry run · jam current<br/>· runtime ceiling · EMERGENCY STOP
    VALVE_CLOSING --> IDLE: 2 s · pressure bled<br/>→ result sent to Node B
    IDLE --> IDLE: idle guard: current or flow<br/>while OFF ⇒ welded relay / leaking valve
```

| Layer | Protection |
|---|---|
| **Hardware** | Inline fuse, physical E-stop switch, flyback diodes at the loads, opto-isolated relays (JD-VCC split), star ground |
| **Node C (owner of the pump)** | Own absolute runtime and volume ceilings, no-flow / dry-run / jam detection, idle guard, hardware watchdog, relays forced off at boot |
| **Node B (decision)** | Gate chain above, in-flight ledger persisted in NVS (survives reboots), daily budget, fault cool-down, operator STOP latch |
| **Link** | CRC16 frames, ACK + bounded retry, freshness token against replay, optional AES-128-GCM ([SRIJAN design](libraries/SRIJAN_Security/docs/DESIGN.md)) |
| **Operator** | One-tap STOP on the display, IRRIGATE NOW behind a two-tap confirmation |

---

## 🖥️ Operator display: PRAGYA HMI

A Raspberry Pi Pico 2 W drives a 3.5″ touch screen inside the gateway and shows everything Node B knows about all three nodes, with live status chips **A · B · C** on every page.

<table>
<tr>
<td align="center"><img src="docs/hmi/1_all_normal_home.png" width="260"/><br/><sub>HOME: all three nodes and the decision</sub></td>
<td align="center"><img src="docs/hmi/1_all_normal_soil.png" width="260"/><br/><sub>SOIL: moisture against WP / start / FC</sub></td>
<td align="center"><img src="docs/hmi/2_irrigating_pump.png" width="260"/><br/><sub>PUMP: run state, dose, IRRIGATE / STOP</sub></td>
</tr>
</table>

Rendered from the real UI code with `tools/render_hmi_screens.py`; one key screen per situation is in [`docs/hmi/`](docs/hmi/).

<details>
<summary><b>💡 Gateway status lamps (readable from across the field)</b></summary>

| Lamp | Meaning |
|---|---|
| 🟢 **Green** · Node B | breathing = healthy · double blink = WiFi down · slow blink = memory / SD warning · off = fault |
| 🔴 **Red** · fault | solid = gateway fault · fast blink = Node C actuator fault |
| 🔵 **Blue** · Node A | solid = alive · slow blink = stale · off = never heard |
| ⚪ **White** · Node C | solid = alive · fast blink = pump running · slow blink = stale |
| 🟡 **Yellow** · attention | solid = operator STOP · slow blink = battery gate closed |

</details>

---

## 🚀 Quick start

```mermaid
flowchart LR
    T["1 · Toolchain<br/>Arduino ESP32 core 3.3.x"] --> K["2 · Secrets<br/>copy *.example files"] --> BU["3 · Bring-up<br/>flash BringUp sketches"] --> FW["4 · Firmware<br/>flash A · B · C"] --> HMI["5 · HMI<br/>copy Pico files"] --> RUN(["6 · Commission<br/>C → B → A → Pico"])
```

```bash
# Verify everything on a PC first: no board needed
python -I tests/run_tests.py          # 20 host test programs
python -I tools/build_all.py          # compile every firmware variant + size table
```

<details>
<summary><b>🔧 Full setup</b></summary>

1. **Toolchain** · Arduino IDE 2 or `arduino-cli` with the ESP32 core **3.3.x** (`esp32:esp32:esp32`). Libraries: LoRa, ArduinoJson, Adafruit BMP280 + BusIO, RTClib, DFRobot_RainfallSensor + DFRobot_RTU, Adafruit INA219.
2. **Secrets** · copy `AgroSmart_NodeB/secrets.h.example` → `secrets.h` and fill in WiFi + cloud. For link security run `python -I tools/gen_srijan_keys.py`. Both files are git-ignored.
3. **Bring-up** · flash `AgroSmart_BringUp_NodeB` (and the Node A / Node C bring-up sketches) first: each connection reports PASS / WARN / FAIL.
4. **Firmware** · flash `AgroSmart_NodeA`, `AgroSmart_NodeB`, `AgroSmart_NodeC`.
5. **HMI** · copy the `AgroSmart_PicoHMI/*.py` files to the Pico; `hmi_demo.py` runs the full UI against a simulated Node B.
6. **Commission** · power Node C → Node B → Node A → Pico. Within two minutes the A · B · C chips turn green.

</details>

<details>
<summary><b>🧪 Test modes (no field needed)</b></summary>

| Switch | Where | What it does |
|---|---|---|
| `DEVELOPMENT_MODE` | Node B `config.h` | Simulated Node A **and** Node C, no radio: exercises the whole pipeline on one board |
| `SIMULATED_NODE_A` | Node B `config.h` | Real radio and **real Node C**, simulated soil readings; Serial commands `vwc 30`, `send`, `stop`, `irrigate` |
| `BENCH_NO_LORA` | Node C `.ino` | Pump test from the Serial Monitor without a radio |
| `hmi_demo.py` | Pico | Full operator display against a scripted Node B |

All switches are off in a production build.

</details>

---

## 🗂️ Repository map

```mermaid
mindmap
  root((SRIJAN AgroSmart))
    Firmware
      AgroSmart_NodeA
      AgroSmart_NodeB
      AgroSmart_NodeC
      Bring-up sketches
    Shared libraries
      AgroSmart_Common · wire contract
      SRIJAN_Security · AES-GCM
    HMI
      AgroSmart_PicoHMI
    Quality
      tests · host unit tests
      tools · build · lint · keys
    Docs
      Hardware · wiring and power
      Drawings · perfboard and enclosure
      Firmware · file map and bench test
      Cloud · database schema
```

| Path | What it is |
|---|---|
| [`AgroSmart_NodeA/`](AgroSmart_NodeA/) | Field node: soil probe over RS-485, GPS time and position, LoRa uplink |
| [`AgroSmart_NodeB/`](AgroSmart_NodeB/) | Gateway: decision engine, irrigation ledger, LoRa, SD, cloud, health, status LEDs |
| [`AgroSmart_NodeC/`](AgroSmart_NodeC/) | Actuator: pump and valve sequencing, fault detection, battery monitor |
| [`AgroSmart_PicoHMI/`](AgroSmart_PicoHMI/) | MicroPython operator display for the Pico 2 W |
| `AgroSmart_BringUp_*` | First-power-on check sketches, one per node |
| [`libraries/AgroSmart_Common/`](libraries/AgroSmart_Common/) | The LoRa wire contract (enums, packed structs, frames), one copy for every node |
| [`libraries/SRIJAN_Security/`](libraries/SRIJAN_Security/) | AES-128-GCM link security and command freshness |
| [`tests/`](tests/) | Host unit tests: no hardware, no ESP32 toolchain |
| [`tools/`](tools/) | Build matrix, lint, include and header checks, key and drawing generators |
| [`docs/`](docs/) | [Hardware](docs/hardware/) (wiring, power, perfboard), [drawings](docs/drawings/), [firmware](docs/firmware/), [cloud](docs/cloud/), [display screens](docs/hmi/); start at the [index](docs/README.md) |

---

## 📏 Engineering conventions

- **Pure logic is hardware-free.** Rules live in modules with no Arduino includes (`decision_core`, `irrigation_ledger`, `ack_tracker`, `manual_stop`, `led_logic`, `idle_guard`, `srijan`, `cloud_http`, `soil_stale`, `gps_core`), each with a host test. Task files only gather inputs and drive pins.
- **One wire contract.** `enums.h`, `structs.h`, `lora_protocol.h` exist once; `tools/check_shared_headers.py` fails if a node shadows them.
- **Pins are tested.** `tests/test_pin_map*.py` rejects flash, console, strapping and double-used pins and checks every pin against its wiring document.
- **Conventional Commits** (`feat(nodeB): …`, `fix(nodeC): …`), one logical change per commit.
- **Secrets never enter git:** `secrets.h` and `srijan_keys.h` are ignored; only `*.example` templates are tracked.

```bash
python -I tools/check_shared_headers.py   # no node may shadow the shared protocol headers
python -I tools/check_includes.py         # include graph: resolved, layered, no cycles
python -I tools/lint_sources.py           # whitespace / line-ending hygiene (--fix repairs it)
```

---

## 📍 Project status

```mermaid
timeline
    title From design to field
    Design : architecture · wire contract · FAO-56 model
    Firmware : three nodes · FreeRTOS gateway · host tests
    Security : SRIJAN AES-GCM · freshness token
    Operator : PRAGYA touch HMI · status lamps
    Bench bring-up : soil probe ✓ · LoRa A→B ✓ · HMI ✓ · WiFi ✓ · weather sensors ✓ · pump + sensors ✓
    Next : Node C integration · full A→B→C loop · field trial
```

| Area | State |
|---|---|
| Node A soil probe + LoRa uplink | ✅ verified on hardware |
| Node B gateway, SD, WiFi, HMI link | ✅ verified on hardware |
| Node C relays, pump, current, battery, flow | ✅ verified with the bring-up sketch |
| Node B weather sensors (BMP280 replaced, rain gauge) | ✅ verified on hardware |
| Node A → Node B decision engine (soil + weather) | 🔄 ready to test |
| End-to-end A → B → C irrigation | 🔄 waiting for the Node C hardware |
| Field trial | ⏳ next |

<div align="center">
<sub>Built for small and large farms that cannot afford to waste water, power, or a harvest.</sub>
</div>
Testing gsched scheduler 
