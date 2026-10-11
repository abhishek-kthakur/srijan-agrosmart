# AgroSmart — SRIJAN precision-irrigation firmware

Closed-loop irrigation system on three ESP32 nodes linked by 433 MHz LoRa.

| Folder | Role | Runtime |
|---|---|---|
| `AgroSmart_NodeA/` | Field sensor: RS-485 soil probe, GPS, LoRa TX | Arduino loop |
| `AgroSmart_NodeB/` | Gateway and decision engine, SD log, Supabase upload, Pi Pico HMI link | FreeRTOS |
| `AgroSmart_NodeC/` | Actuator: pump, valve, flow meter, current sensing | `millis()` state machine |
| `libraries/SRIJAN_Security/` | AES-128-GCM security library (not yet integrated into any node) | library |

`structs.h`, `enums.h` and `lora_protocol.h` are copied into each node and must
stay semantically identical across nodes.

## Build (no hardware required)

Toolchain: ESP32 Arduino core 3.3.10, board `esp32:esp32:esp32`.

```
arduino-cli compile --fqbn esp32:esp32:esp32 --libraries <sketchbook>/libraries <node folder>
```

Third-party libraries used: LoRa 0.8.0, Adafruit INA219 1.2.3, Adafruit BusIO 1.17.4,
Adafruit BMP280 3.0.0, Adafruit Unified Sensor 1.1.15, DFRobot RainfallSensor 1.0.0,
RTClib 2.1.4, ArduinoJson 7.4.3.

## Credentials

Node B needs WiFi and Supabase credentials. They must never be committed:
keep them in an untracked `secrets.h` (see `.gitignore`).

## Commit convention

Conventional Commits: `type(scope): summary`, where type is one of
`feat`, `fix`, `refactor`, `docs`, `test`, `build`, `chore` and scope is
`nodeA`, `nodeB`, `nodeC`, `security`, `protocol` or `cloud`.
One concern per commit; the body states why, the risk, and how it was verified.
