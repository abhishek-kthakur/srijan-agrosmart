# Node B - file map

What every file in `AgroSmart_NodeB/` is for and what it depends on. The folder is flat on purpose: the
Arduino build only compiles sources in the sketch root (and a `src/` folder), and a flat layout keeps
every file visible in the IDE. `python tools/check_includes.py` enforces the rules in section 4, including
that every source file is named in this document.

## 1. Layers

```
  AgroSmart_NodeB.ino          creates queues, mutexes and tasks, prints the boot report
          |
  *_task.cpp                   one FreeRTOS task per job (radio, decisions, cloud, SD, UART, LEDs, ...)
          |
  queues.h  sync.h  tasks.h  logger.h  health_task.h      shared plumbing used by the tasks
          |
  pure logic (no Arduino, no FreeRTOS, tested on a PC)    decisions, ledger, ACK retries, LED rules ...
          |
  libraries/AgroSmart_Common   radio message layout shared with Node A and Node C
  libraries/SRIJAN_Security    link security (optional, off by default)
```

A task may use the layers below it. A pure-logic module may use nothing but the C standard library, the
shared protocol headers and other pure modules, so it stays testable without hardware.

## 2. Files

### Entry point
| File | What it does |
|---|---|
| `AgroSmart_NodeB.ino` | `setup()`: mutexes, I2C buses, SD mount and farm profile, queues, Pico UART, starts the tasks with checked creation, prints the NODE B BOOT REPORT. `loop()` is unused. |

### Configuration (compile-time)
| File | What it does |
|---|---|
| `config.h` | Firmware version, timings, limits, thresholds, `DEVELOPMENT_MODE` switch, `SRIJAN_ENABLED`. Includes `secrets.h`. |
| `pins.h` | Every GPIO and I2C address of Node B (checked by `tests/test_pin_map.py` against `docs/hardware/system-wiring.md`). |
| `secrets.h` | **Local only, not in Git.** WiFi and Supabase credentials. Copy from `secrets.h.example`. |
| `srijan_keys.h` | **Local only, not in Git.** Link keys for this node. Made by `tools/gen_srijan_keys.py`; template `srijan_keys.h.example`. |

### Shared plumbing
| File | What it does |
|---|---|
| `queues.h` | `extern` handles of the ten queues and `pushLog()` (one log entry to both the cloud and SD queues). |
| `sync.h` | Mutex helpers: `lockSPI`, `lockI2C0`, `lockI2C1`, `lockPiLink`. |
| `sd_bus.h` | The dedicated HSPI object `spiSD` used for the SD card. |
| `tasks.h` | Prototypes of the task functions, `loraCommandPathReady()`, `loraRadioOnline()`. |
| `logger.h` | `LOG_DEBUG/INFO/WARN/ERROR` macros (`[time] [module] [level] message`). |
| `cloud_types.h` | Records passed from the decision task to the cloud task (Node B only, never sent over the radio). |
| `uart_protocol.h` | The three single-byte commands from the Pico display (`0xA1` irrigate, `0xA2` emergency stop, `0xA3` status request). |
| `config_manager.h`, `config_manager.cpp` | Loads `/CONFIG/farm_profile.json` from the SD card into `activeProfile`; the caller holds the SPI lock. |

### Pure logic (unit-tested on a PC, see `tests/nodeB/`)
| File | What it does | Test |
|---|---|---|
| `decision_core.h`, `decision_core.cpp` | The irrigation decision rules: sensor and profile validation, VWC median filter, the safety and operational gates in priority order, the FAO-56 water balance (TAW, RAW, deficit) and the dose with its caps. | `test_decision_core.cpp` |
| `irrigation_ledger.h`, `irrigation_ledger.cpp` | Water accounting: ordered against delivered volume, daily total, the one in-flight command, fault cool-down and duplicate-feedback guard. Persisted in NVS by the decision task. | `test_irrigation_ledger.cpp` |
| `ack_tracker.h`, `ack_tracker.cpp` | Send, wait for ACK, retry and give up, for one command at a time. | `test_ack_tracker.cpp` |
| `manual_stop.h`, `manual_stop.cpp` | Sticky operator emergency-stop latch that blocks automatic irrigation for a hold period. | `test_manual_stop.cpp` |
| `led_logic.h`, `led_logic.cpp` | Decides what the five single-colour status LEDs show and their PWM levels. | `test_led_logic.cpp` |
| `cloud_http.h` | Classifies an HTTP status from the cloud (done, retry, or drop the record). | `test_cloud_http.cpp` |

### Tasks (one FreeRTOS task each)
| File | Core | What it does |
|---|---|---|
| `lora_task.cpp` | 1 | LoRa radio: receives Node A readings and Node C heartbeats/feedback, sends commands with ACK retry, freshness token, optional SRIJAN. Retries a missing radio every 10 s. |
| `environment_task.h`, `environment_task.cpp` | 1 | Reads BMP280 (air temperature, pressure), DS3231 clock and SEN0575 rain gauge; adds them to each sensor record. |
| `decision_task.cpp` | 1 | Runs each sensor record through `decision_core` (gates, FAO-56 water balance, dose), persists the ledger and the time of the last watering (so the settle time survives a reboot), queues commands, records Node C results and logs every decision. |
| `health_task.h`, `health_task.cpp` | 0 | Health monitor and watchdog: heap, buses, node liveness, stack watermarks, queue depths; sends status frames to the Pico; controlled reboot on persistent faults. |
| `cloud_task.h`, `cloud_task.cpp` | 0 | WiFi and Supabase uploads (sensor records, decisions, irrigation events, system logs, node health) with retry. |
| `sd_task.cpp` | 1 | Archives records and logs to CSV on the SD card. |
| `uart_task.cpp` | 1 | Receives the Pico's operator commands (irrigate now, emergency stop, status request). |
| `led_task.h`, `led_task.cpp` | 1 | Drives the PCA9685 LED driver from `led_logic`. |
| `mock_task.h`, `mock_task.cpp` | 1 | Bench simulation of Node A and Node C. Compiled only with `DEVELOPMENT_MODE`. |

## 3. Data flow (queues)

| Queue | Producer | Consumer | Carries |
|---|---|---|---|
| `sensorQueue` | `lora_task` (`mock_task` in bench) | `decision_task` | fused sensor records |
| `commandQueue` | `decision_task`, `uart_task` | `lora_task` (`mock_task`) | irrigation and stop commands |
| `feedbackQueue` | `lora_task` (`mock_task`) | `decision_task` | Node C feedback (started, done, failed) |
| `cloudQueue` | `decision_task` | `cloud_task` | sensor record plus decision |
| `cloudEventQueue` | `decision_task` | `cloud_task` | one irrigation cycle (ordered against delivered) |
| `sdQueue` | `decision_task` | `sd_task` | records for the CSV archive |
| `irrigationLogQueue` | `decision_task` | `sd_task` | irrigation feedback CSV |
| `logQueue` / `sdLogQueue` | any task via `pushLog()` | `cloud_task` / `sd_task` | system log entries |
| `heartbeatQueue` | `lora_task` | none (reserved) | Node C heartbeats are used directly by `health_task`; the queue is fire-and-forget and its "full" state is expected |

## 4. Rules enforced by `tools/check_includes.py`

1. Every quoted include resolves to a file of the node, a shared library header, or an allowed local or third-party header.
2. Pure-logic modules include only the C standard library, shared protocol headers and other pure modules.
3. No include cycles between the node's headers.
4. No header is left without a user.
5. Every source file of Node B appears in this document.

Related checks: `tools/check_shared_headers.py` (no node may hold its own copy of the protocol headers),
`tests/test_uart_contract.py` (Pico packet layout against the real structs), `tests/test_pin_map.py` (pins).
