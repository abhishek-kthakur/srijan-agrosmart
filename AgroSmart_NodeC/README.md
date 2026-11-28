# Node C · Water controller

A sealed box at the water source, inline with the delivery pipe. When the gateway (Node B) asks for water it opens
the valve, starts the pump, counts the litres on a flow meter and stops at the target, then reports what was really
delivered. It enforces its own limits and never trusts a command blindly.

| Function | Hardware |
|---|---|
| Switch the pump and the valve | Two-channel opto-isolated relay board (active-LOW) |
| Prove the delivery | YF-S201 flow meter (pulses per litre, calibrated with a bucket) |
| Watch the pump | ACS712 current sensor in the pump line |
| Watch the battery | INA219 on the 12 V supply; Node B holds irrigation below 11.2 V |
| | ESP32-WROOM-32, SX1278 (Ra-02) LoRa, two LEDs (radio received, pump on) |

## Safety it enforces on its own

* Relays forced off before the pins become outputs, so nothing switches during a reset.
* Its own runtime and volume ceilings, whatever the command says.
* Stops on no flow, dry run (current too low) or jam (current too high); an idle guard detects a welded relay or a
  leaking valve while everything should be off.
* A command must carry a fresh token from its latest heartbeat, so a recorded command can not be replayed later.
* A hardware watchdog restarts it if the loop ever stops.

The electrical protection around it (fuse, E-stop switch, flyback diodes, star grounding) is in
[`docs/hardware/node-c-wiring-and-safety.md`](../docs/hardware/node-c-wiring-and-safety.md).

## Files

| File | Purpose |
|---|---|
| `AgroSmart_NodeC.ino` | Start-up order, main loop, watchdog; `BENCH_NO_LORA` test harness |
| `actuators.*` | Valve and pump sequence, flow counting, current monitoring, fault stops |
| `idle_guard.*` | Welded-relay and leaking-valve detection while idle (pure logic, host-tested) |
| `sensors.*` | INA219 battery voltage |
| `comms.*` | Radio: commands, ACKs, results, heartbeats |
| `diagnostics.*` | Reset reason and boot counter |
| `config.h`, `pins.h` | Limits, calibration (`DIVIDER_SCALE`, `PULSES_PER_LITER`), pin map |

## Build and wire

* Arduino ESP32 core 3.3.x, board "ESP32 Dev Module"; or `python -I tools/build_all.py --only NodeC`.
* First power-on: flash [`AgroSmart_BringUp_NodeC`](../AgroSmart_BringUp_NodeC/) to switch the relays by hand and read
  the current, flow and battery sensors, before connecting a real pump.
