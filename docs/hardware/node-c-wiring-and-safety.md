# Node C - wiring and electrical safety (ESP32-WROOM-32)

Node C is the water controller: a sealed box at the water source with the pump and valve relays, flow meter,
pump current sensor, battery monitor and LoRa radio. This page is the wiring side of `AgroSmart_NodeC/pins.h`
(`tests/test_pin_map_nodes.py` fails if the two disagree) and the protection the 12 V side needs before it
switches a real pump.

## 1. Final pin map

| ESP32 GPIO | Signal | Connects to | Note |
|---|---|---|---|
| **18** | LoRa SCK | SX1278 SCK | VSPI native pin |
| **19** | LoRa MISO | SX1278 MISO | VSPI native pin |
| **23** | LoRa MOSI | SX1278 MOSI | VSPI native pin |
| **5** | LoRa NSS | SX1278 NSS | VSPI native chip select |
| **14** | LoRa RST | SX1278 RST | plain output |
| **4** | LoRa DIO0 | SX1278 DIO0 | plain GPIO, not a boot pin |
| **25** | Pump relay | relay board IN1 | active-LOW: LOW = pump on |
| **26** | Valve relay | relay board IN2 | active-LOW: LOW = valve open |
| **27** | Valve zone 2 | reserved | defined for the protocol; no third relay fitted |
| **34** | Flow meter pulses | flow meter signal, through the divider | input-only, ADC1 |
| **35** | Pump current | ACS712 OUT, through the divider | input-only, ADC1 |
| **21** | I2C SDA | INA219 SDA | default I2C pin |
| **22** | I2C SCL | INA219 SCL | default I2C pin |
| **17** | LED "radio received" | LED + resistor | blinks on a valid LoRa packet |
| **16** | LED "pump on" | LED + resistor | on while the pump relay is energised |

Never used: **0, 2, 12, 15** (boot-strapping), **6-11** (flash), **1, 3** (USB serial).
Free: **13, 32, 33, 36, 39** (36 and 39 are input-only).

## 2. Signal conditioning

* **Flow meter (YF-S201 type, 5 V pulse output).** Signal through a series resistor to the GPIO 34 node, a
  resistor from that node to ground and 0.1 uF from the node to ground (filters turbulence chatter). The
  divider must bring the 5 V pulse to about 3 V. The firmware converts pulses with F(Hz) = 7.5 x Q(L/min)
  (450 pulses per litre); calibrate with a bucket and a stopwatch.
* **Pump current sensor (ACS712, 5 V supply).** Divider on GPIO 35. Measure both resistors and put the real
  ratio R2/(R1+R2) into `DIVIDER_SCALE` in `config.h`. The zero-current level is measured at every boot with
  the pump confirmed off.
* **Current bench build:** ACS712 divider R1 = 9.76 kohm (OUT to GPIO 35), R2 = 11.65 kohm (GPIO 35 to GND),
  ratio 0.544 (`DIVIDER_SCALE` 0.544138); flow divider 3.465 + 3.562 kohm in series on top, 11.567 kohm below.
  Bench check: the ACS712 output must **rise** when the pump starts; if it falls, swap the wires on IP+ / IP-.
* **ACS712 variant.** `config.h` assumes the **30 A** module (66 mV/A). Check the marking on your module; if it
  is not the 30 A one, set `ACS712_MV_PER_A` to 100.0 (20 A) or 185.0 (5 A), or every current reading and fault
  threshold is wrong. The bench pump drew a current consistent with the 30 A setting (about 4 A, see section 7).
* **Battery monitor (INA219, I2C address 0x40, VCC 3.3 V).** Both Vin+ and Vin- go to the 12 V positive after
  the fuse: the firmware reads only the bus voltage, so no pump current passes through the module's small
  shunt. Its GND joins the common ground. Node B reads the voltage from Node C's heartbeat and stops irrigating
  below 11.2 V (it resumes at 11.8 V).

## 3. Relay board

* Two-channel, opto-isolated, **active-LOW**. Logic side (VCC, IN1, IN2) from the ESP32 3.3 V, coil side
  (JD-VCC) from the 5 V rail, with the **JD-VCC jumper removed** so a coil-side fault can not reach the 3.3 V
  logic. Leaving the jumper fitted is the easiest mistake to make with this module.
* The firmware sets both relay pins HIGH (off) before it makes them outputs, and again after. If the inputs
  float at the very first instant of reset on your board, add a 10 kohm pull-up to 3.3 V on each IN line.
* Load wiring uses **COM and NO** only; NC stays empty (on NC the pump would run whenever the relay is off).

## 4. Electrical safety: protection layers, before any real pump is connected

Each layer catches a different failure; none of them replaces another.

| Layer | What | Why |
|---|---|---|
| 1. Overcurrent | **7.5 A slow-blow fuse** inline on the 12 V feed, before both relay COMs | The pump is rated 3.5 A and the valve holds about 0.3-0.8 A; the fuse rides through start-up inrush but opens on a short long before the wiring overheats |
| 2. Kill switch | **Physical E-stop switch** between the fuse and the 12 V distribution point, reachable without opening the box | The only stop that works even if the ESP32 has hung, browned out or has a bug |
| 3. Wire gauge | **18 AWG** minimum up to about 3 m, 16 AWG beyond, 14 AWG past about 5 m | Keeps voltage drop small at full pump current and stops wires heating under a fault |
| 4. Isolation | Opto relays with the JD-VCC jumper removed (section 3) | A coil-side fault can not back-feed the 3.3 V logic |
| 5. Current path | 12 V → relay 1 NO → ACS712 IP+ → IP- → pump +; valve on relay 2 NO | Only the pump current passes the current sensor |
| 6. Flyback diodes | **1N4007 across the pump and across the valve, at the load**, stripe (cathode) on the + wire | The inductive spike recirculates locally instead of resetting the ESP32; at the load it also stays out of the ACS712 reading. **A reversed diode shorts the supply when the relay closes**: check the stripe before connecting the battery. |
| 7. Grounding | All grounds (12 V return, buck IN- and OUT-, ESP32, relay logic, sensors) meet at **one star point**; pump and valve currents never flow through breadboard or signal ground | Ground shifts from switching several amps otherwise appear as noise on the current and flow readings |

```
12 V + ─[7.5 A slow-blow fuse]─[E-stop]─┬─ relay 1 COM;  relay 1 NO ─ ACS712 IP+ ─ IP- ─ pump + ┐
                                        ├─ relay 2 COM;  relay 2 NO ─ valve + ┐               │ 1N4007 at each load,
                                        ├─ INA219 Vin+ and Vin-              │               │ stripe on +
                                        └─ buck IN+  → 5.0 V rail (relay JD-VCC, ACS712, flow meter, ESP32 VIN)
12 V - ── star ground ── pump -, valve -, buck IN-/OUT-, ESP32 GND, sensors
```

Also: the LoRa antenna must be fitted before the radio is ever powered, and a bulk capacitor (and a TVS diode
if a solar charge controller feeds the battery) near the relay board's 12 V input is cheap extra protection.

## 5. Power

* The 12 V battery feeds the relay contacts (through the fuse and the E-stop), the INA219 sense line and a
  buck converter set to **5.0 V** (adjust it with a meter before connecting anything).
* The 5 V rail feeds the relay coils (JD-VCC), the ACS712, the flow meter and the ESP32 VIN pin. While the
  ESP32 is on USB for flashing, leave its VIN unconnected.
* LoRa module: 3.3 V only, 100 uF capacitor close to the module.

## 6. Before first power (no pump connected)

1. Continuity-check every pin in section 1 against its module pin, and every layer in section 4.
2. With the relay board connected and no 12 V present, power the ESP32 alone: both relays must stay off,
   including during reset.
3. Flash `AgroSmart_BringUp_NodeC`: relays by hand from the serial monitor (each switch-on ends by itself),
   live ACS712 and flow levels, INA219 battery voltage.
4. Connect 12 V with no pump and confirm the relay clicks follow the commands; then the pump and valve last,
   with the fuse fitted and the pump inlet in water.
5. Flash `AgroSmart_NodeC`: LoRa start-up, zero-current calibration line, `Node C ready`.

## 7. Bench results and open items

* Measured on the bench (bring-up sketch, ACS712 on USB 5 V): zero level steady across runs; output rises
  with the pump running by an amount that corresponds to about 4 A with the 30 A setting, close to the pump's
  3.5 A rating. This sits near the firmware's 5 A jam limit, so `JAM_CURRENT_A` and the idle-guard threshold
  are to be set from a measurement with the ACS712 on the buck's 5.0 V and water flowing through the valve.
* To confirm: ACS712 chip marking, flow meter calibration constant after the bucket test.
