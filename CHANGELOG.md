# Changelog

All notable changes to SRIJAN AgroSmart. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/)
and the project uses [Semantic Versioning](https://semver.org/). Commit messages follow
[Conventional Commits](https://www.conventionalcommits.org/), so every entry traces back to commits in the history.

> **Radio protocol versions** are tracked separately (`LORA_PROTOCOL_VERSION` in `libraries/AgroSmart_Common`).
> All three nodes must run firmware with the same protocol version.

## [Unreleased]: bench commissioning

### Added
- Node B **simulated Node A** test mode (`SIMULATED_NODE_A`): real radio and real Node C with made-up soil readings, plus Serial commands `vwc`, `send`, `stop`, `irrigate`.
- Node B WiFi diagnostics: the failure reason and the list of visible networks are logged.
- Bring-up sketches for Node A (soil probe and GPS) and Node C (relays, pump, ACS712, INA219, flow), and a pump-current check.
- PRAGYA HMI white-screen diagnostic (`bringup/hmi_diag.py`).
- Reference circuits for PCB design (`docs/circuits`): system overview, Node A, Node B, PRAGYA HMI and Node C on A3 sheets, with connection tables and parts lists, generated and checked by `tools/gen_reference_circuits.py` (pin maps from `pins.h`, no 5 V output on a 3.3 V pin, supply ranges, drawing connectivity).
- Repository front matter: README with architecture, sequence, decision and state diagrams; LICENSE (MIT); CONTRIBUTING; SECURITY; issue and pull-request templates; firmware build CI.

- Cross-node constant check (`tests/test_cross_node_constants.py`): the LoRa radio settings of Node A, B and C, the pump flow rate and low-battery limit shared by Node B and C, Node B's runtime and dose against Node C's ceilings, the command-token age against Node C's heartbeat period, and the Pico link baud rate must agree.

### Changed
- Node B decision rules moved out of `decision_task` into the pure module `decision_core`: sensor and profile validation, the VWC median filter, the safety and operational gates in priority order, the FAO-56 water balance and the dose caps. Behaviour is unchanged; every gate, its order and boundaries, the README worked example and each dose cap are now covered by host tests (`tests/nodeB/test_decision_core.cpp`).

### Fixed
- **Node B** keeps the settle time across a reboot: the time of the last irrigation that delivered water is stored in NVS and restored at start-up, so a reboot right after watering can no longer start the next dose before the soil has absorbed the previous one.
- **Node B** rejects a farm profile with 0 % irrigation efficiency (the dose divides by it) and a profile with NaN in any field, which used to pass every range check; field capacity and wilting point must also lie within 0–100 % and the rain lock must not be negative.
- **Node A** reads the ZTS-3002 soil probe through the MAX485's stray turnaround byte; EC is now reported in µS/cm.
- **Node C** current-sensor divider calibrated to the fitted resistors; the pump-on LED works; the zero-current boot hint is correct.

### Verified on hardware
- Node A soil probe and LoRa uplink; Node A → Node B link; Node B WiFi, SD and PRAGYA HMI; Node C relays, pump current and battery monitor.

## [0.5.0] · 2026-11-01: operator display

### Added
- **PRAGYA HMI** for the 3.5″ parallel touch display on a Pi Pico 2 W: six pages, live A · B · C status chips, IRRIGATE NOW with two-tap confirmation, one-tap STOP, and a full simulated Node B for evaluation without hardware.
- Bring-up scripts for the display and its resistive touch panel.
- Five single-colour status lamps on Node B with pattern-coded node status.

## [0.4.0] · 2026-10-20: hardware readiness

### Added
- Single shared copy of the wire contract (`AgroSmart_Common`) and a Pico ↔ ESP32 UART contract test.
- Checked Node B start-up with a boot report and memory budget; bare-ESP32 bench-test guide.
- Include-graph check, Node B file map, wiring pages and pin-map tests for Node A and Node C.
- Power plan for a 12.8 V LiFePO4 battery, indicator-panel design, perfboard design and a drawing set generated from one checked data model.
- Uniform clang-format style; Node B bench build variant.

### Fixed
- Bare-board behaviour: LoRa retry instead of halting, a quiet Pico link, rate-limited LED log; bench mode can irrigate.

## [0.3.0] · 2026-10-17: secure, replay-proof links (protocol v3)

### Added
- **SRIJAN** AES-128-GCM link security (rewritten, testable core, ESP32 adapters, key tooling) with per-link keys and a persisted replay floor, behind `SRIJAN_ENABLED`.
- **Freshness token** issued in Node C's heartbeat, closing jam-and-delay replay of irrigation commands.
- Node C **idle guard** (welded relay / leaking valve detection); cloud uploads with fleet health.
- Conflict-free Node B pin map, rain gauge on I2C-1 with a 24 h window.
- First-power-on bring-up sketch for Node B, wiring document and pin-map guard test.
- Build-all, lint and format scripts.

## [0.2.0] · 2026-10-15: reliable delivery (protocol v2)

### Added
- ACK status codes, time-limit status and reboot info in the heartbeat (protocol v2).
- Non-blocking command delivery with retries and undelivered handling.
- **Irrigation ledger** (in-flight command, daily budget, fault cool-down) and a sticky operator STOP, both with host tests.
- Node C validates commands, sends ACKs and reports time-limit stops.
- Self-recovering, self-diagnosing Node A.
- Host unit-test harness and the first CI workflow.

### Fixed
- I2C-0 and Pico link access serialised; one rejected record no longer blocks all cloud uploads.

## [0.1.0] · 2026-10-11: baseline

### Added
- Baseline firmware for Node A (field sensor), Node B (gateway and decision engine) and Node C (actuator).
- GPS position and UTC time on Node A; Pi Pico HMI (first version); Supabase cloud schema.

### Fixed
- Credentials moved out of the source into an untracked `secrets.h`.
- Watchdog reboot loop in the environment task; SD card moved to the HSPI bus so the farm profile loads.
- IRRIGATE NOW needs a confirmation; implausible GPS dates are rejected as a time source.

[Unreleased]: https://github.com/abhishek-kthakur/srijan-agrosmart/compare/v0.5.0...HEAD
[0.5.0]: https://github.com/abhishek-kthakur/srijan-agrosmart/compare/v0.4.0...v0.5.0
[0.4.0]: https://github.com/abhishek-kthakur/srijan-agrosmart/compare/v0.3.0...v0.4.0
[0.3.0]: https://github.com/abhishek-kthakur/srijan-agrosmart/compare/v0.2.0...v0.3.0
[0.2.0]: https://github.com/abhishek-kthakur/srijan-agrosmart/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/abhishek-kthakur/srijan-agrosmart/releases/tag/v0.1.0
