# Node C - hardware wiring (ESP32-WROOM-32)

Node C is the actuator node: pump and valve relays, flow meter, pump current sensor, battery monitor and
LoRa. This page is the wiring side of `AgroSmart_NodeC/pins.h`; `tests/test_pin_map_nodes.py` fails if the
two disagree. The electrical safety design (fuse, flyback diodes, isolation, grounding) is written up in
`nodeC_architecture.md`; this page does not repeat it, it ties it to the pins.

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

* **Flow meter (YF-S201 type, 5 V pulse output).** Signal goes through a 10 kohm series resistor to the
  GPIO 34 node, with 15 kohm from that node to ground. 5 V becomes 3.0 V. The firmware converts pulses with
  F(Hz) = 7.5 x Q(L/min); calibrate with a bucket and a stopwatch.
* **Pump current sensor (ACS712, 5 V supply).** Same 10 kohm / 15 kohm divider on GPIO 35. Measure the two
  resistors with a multimeter and put the real ratio R2/(R1+R2) into `DIVIDER_SCALE` in `config.h`.
  The zero-current level is measured at every boot with the pump confirmed off.
  Current bench build: R1 = 9.76 kohm (OUT to GPIO 35), R2 = 11.65 kohm (GPIO 35 to GND), ratio 0.544
  (`DIVIDER_SCALE` 0.544138); the flow divider is 3.465 + 3.562 kohm in series on top, 11.567 kohm below.
  Bench check: the ACS712 output must rise when the pump starts; if it falls, swap the wires on IP+ / IP-.
* **ACS712 variant.** `config.h` assumes the **30 A** module (66 mV/A). The older `nodeC_architecture.md`
  mentions the 20 A module (100 mV/A). Check the marking on your module; if it is not the 30 A one, set
  `ACS712_MV_PER_A` to 100.0 (20 A) or 185.0 (5 A) or every current reading and fault threshold will be wrong.
* **Battery monitor (INA219, I2C address 0x40).** Wire it across the 12 V supply rail, not in the pump line.
  Node B reads the battery voltage from Node C's heartbeat and stops irrigating when it is low.

## 3. Relay board

* Two-channel, opto-isolated, **active-LOW**. Logic side powered from the ESP32 3.3 V, coil side (JD-VCC)
  from the 5 V rail, with the JD-VCC jumper physically removed so the two sides stay isolated.
* The firmware sets both relay pins HIGH (off) before it switches them to outputs. Before that, at the very
  first instant after reset, the pins float. If your board's inputs are weak, add a 10 kohm pull-up to 3.3 V
  on each IN line so a relay can not click during boot.
* Pump and valve each need a flyback diode at the load, and the 12 V feed needs the inline fuse described
  in `nodeC_architecture.md`. Fit these before the first power-on with a real pump.

## 4. Power

* The 12 V supply feeds the relay contacts (through the fuse and an emergency-stop switch), the INA219 sense
  and a regulator for the 5 V rail. The 5 V rail feeds the relay coils, the ACS712 and the flow meter;
  `nodeC_architecture.md` describes how the ESP32 itself is powered.
* All grounds join at one point. Run the pump and valve wiring away from the ACS712, flow and LoRa signal
  wires.
* LoRa module: 3.3 V only, 100 uF capacitor near the module, antenna fitted before power.

## 5. Before first power (no pump connected)

1. Continuity-check every pin in section 1 against its module pin.
2. With the relay board connected and no 12 V present, power the ESP32 alone: both relays must stay off,
   including during the reset.
3. Flash `AgroSmart_NodeC` and open the serial monitor at 115200 baud: LoRa start-up, then the zero-current
   calibration line. The pump LED must stay off.
4. Only then connect 12 V, still with no pump, and confirm the relay clicks follow the commands.
5. Connect the pump and valve last, with the fuse fitted.

## 6. To confirm on the bench

* ACS712 variant (section 2) and the measured divider resistors.
* Relay board is active-LOW (the code assumes it).
* Flow meter calibration constant after the bucket test.
* Idle-guard and fault thresholds in `config.h`: they are estimates until real running currents are logged.
