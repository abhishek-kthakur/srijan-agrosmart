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
- Repository front matter: README with architecture, sequence, decision and state diagrams; LICENSE (MIT); CONTRIBUTING; SECURITY; issue and pull-request templates; firmware build CI.

### Fixed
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
- First-power-on bring-up sketch for Node B, boot report with memory budget, wiring documents and pin-map tests for all nodes.
- Perfboard design and a drawing set generated from one checked data model; power plan for a 12.8 V LiFePO4 battery.
- Build matrix (`tools/build_all.py`), lint, formatting and include-graph checks.

## [0.3.0] · 2026-10-17: secure, replay-proof links (protocol v3)

### Added
- **SRIJAN** AES-128-GCM link security with per-link keys and a persisted replay floor (`SRIJAN_ENABLED`).
- **Freshness token** issued in Node C's heartbeat, closing jam-and-delay replay of irrigation commands.
- Node C **idle guard** (welded relay / leaking valve detection), cloud uploads with fleet health.
- Single shared copy of the wire contract (`AgroSmart_Common`) and a Pico ↔ ESP32 UART contract test.

## [0.2.0] · 2026-10-15: reliable delivery (protocol v2)

### Added
- ACK status codes, non-blocking command delivery with retries and undelivered handling.
- **Irrigation ledger** (in-flight command, daily budget, fault cool-down) persisted in NVS; sticky operator STOP.
- Host unit-test harness and the first CI workflow.

### Fixed
- Watchdog reboot loop in the environment task; SD card moved to the HSPI bus so the farm profile loads.

## [0.1.0] · 2026-10-11: baseline

### Added
- Baseline firmware for Node A (field sensor), Node B (gateway and decision engine) and Node C (actuator).
- GPS position and UTC time on Node A; Pi Pico HMI (first version); Supabase cloud schema.

[Unreleased]: https://github.com/01AbhiThakur/srijan-agrosmart/compare/v0.5.0...HEAD
[0.5.0]: https://github.com/01AbhiThakur/srijan-agrosmart/compare/v0.4.0...v0.5.0
[0.4.0]: https://github.com/01AbhiThakur/srijan-agrosmart/compare/v0.3.0...v0.4.0
[0.3.0]: https://github.com/01AbhiThakur/srijan-agrosmart/compare/v0.2.0...v0.3.0
[0.2.0]: https://github.com/01AbhiThakur/srijan-agrosmart/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/01AbhiThakur/srijan-agrosmart/releases/tag/v0.1.0
