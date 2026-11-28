# Node B - power from a 12.8 V LiFePO4 battery

Decision: Node B and everything on it (ESP32, radio, SD, sensors, Pico display, status LEDs) run from one
**12.8 V, 12 Ah LiFePO4 battery**. This page is the power architecture. Figures marked **estimate** come from
the typical/peak currents already used in `system-wiring.md` and must be replaced by measurements on the bench.

## 1. The battery in numbers

| Property | Value | Note |
|---|---|---|
| Chemistry | LiFePO4, 4 cells in series (4S) | 3.2 V nominal per cell |
| Nominal voltage | 12.8 V | |
| Full charge | about 14.4-14.6 V | 3.6-3.65 V per cell, set by the charger |
| Resting full | about 13.3-13.6 V | |
| Empty / BMS cut-off | about 10-11 V | usually 2.5-2.8 V per cell |
| Energy | 12.8 V x 12 Ah = 153.6 Wh | about 135-140 Wh usable |

LiFePO4 voltage is almost flat for most of the discharge, so voltage alone says little about the charge left;
it only warns reliably when the pack is nearly empty. Every part on the rail must tolerate **about 10 V to
14.6 V**.

## 2. Architecture

```
 battery + -[main fuse]-[isolator switch]-[TVS]---[buck 12.8 V -> 5 V, >= 3 A]--- 5 V rail ---+--> ESP32 VIN
 (BMS output)                                                                                  +--> SD module, Pico VSYS
                                                                                               +--> 5 status LEDs (through their resistors)
 battery - ------------------------------------ common ground (single star point) ----------------
```

* **5 V rail:** a buck converter (step-down) from the battery to 5 V, rated for at least 3 A and for an input
  well above 14.6 V (30 V or more), preferably synchronous (efficiency 90% or better). Adjust and **check the
  output with a meter (5.0-5.1 V) before connecting the ESP32**. Node C already uses a buck module of the same
  kind (LM2596) for its 5 V.
* **3.3 V rail:** unchanged, from the ESP32 board's own regulator.
* **Status LEDs:** the five 5 mm LEDs take their anode supply from this regulated 5 V rail through their resistors
  (220-330 ohm); the PCA9685 channel pins sink their current. About 50 mA with all five lit (estimate).
* **One common ground:** the battery negative is the single ground point for ESP32, buck converter, LEDs
  and the Pico.

## 3. Protection

| Item | Specification | Why |
|---|---|---|
| Main fuse | 2 A (fast or medium), in the battery positive wire within about 15 cm of the battery | the pack can deliver very large currents; a wiring fault must blow the fuse, not the wire |
| Isolator switch | rated for the load, in the positive wire after the main fuse | safe service and storage |
| Reverse-polarity protection | series diode or P-channel MOSFET on the input | wrong connection on the first install |
| TVS diode | standoff voltage 15 V or higher | charger or solar spikes |
| Wiring | at least 0.5 mm2 (20 AWG) from the battery, ferrules on every screw terminal, strain relief | vibration and loose connections |

The BMS inside the pack protects the cells; it does not protect the wiring. The fuses are the wiring
protection. A BMS over-discharge cut-off switches the whole pack off, so Node B simply loses power: SD writes
in flight could be lost. Section 5 reduces that risk.

## 4. Runtime estimate (to be measured)

Worst-case and typical loads, using the budget in `system-wiring.md` and the five status LEDs (about 50 mA with all five
lit, about 20 mA on average with their normal patterns; both from the resistor values, to be measured on the bench):

| Load | Power at the battery (estimate) |
|---|---|
| 5 V rail at its peak (0.61 A without LEDs) plus all five LEDs lit (0.05 A), divided by 85% buck efficiency | about 3.9 W |
| 5 V rail typical (0.2-0.3 A) plus the LEDs' average (0.02 A), divided by 85% buck efficiency | about 1.3-1.9 W |

| Case | Total | Runtime from about 138 Wh usable |
|---|---|---|
| Worst case (peak load, all LEDs lit) | about 3.9 W | about 35 hours |
| Typical load | about 1.3-1.9 W | about 73-106 hours (3-4.4 days) |

So **a charged pack lasts from about a day and a half (worst case) to about three to four days (typical) without
charging.** For continuous field operation Node B needs a charging source (solar controller with a LiFePO4 profile, or
mains with a LiFePO4 charger), sized from the measured average power.

The gateway's solar panel (on top of the pole) charges this pack through the charge controller; its size follows from
the measured average power in section 6.

Charging must use a **LiFePO4 profile** (constant voltage about 14.4-14.6 V, no equalise or desulphation
mode intended for lead-acid batteries). Connect Node B to the battery's output terminals, not directly to the
charger.

## 5. What this needs from the firmware

1. **Battery voltage measurement for Node B itself (recommended).** An INA219 current/voltage sensor on I2C
   bus 0 (address 0x40, which is free on that bus; the PCA9685 at the same address is on bus 1) placed in the
   battery positive wire measures voltage and current. It gives: a low-battery indication (the FAULT LED and the log), the real consumption
   for sizing the charger, and a way to verify this page's estimates on Monday. Node C already uses the same
   chip and library.
2. **Thresholds written for another chemistry must be revisited.** `BATTERY_LOW_VOLTAGE` (11.2 V) and
   `BATTERY_RECOVERY_VOLTAGE` (11.8 V) are lead-acid-style values; for LiFePO4 11.2 V is close to empty, so a
   warning at that point leaves little time. Suggested starting points for Node B's own pack, to be confirmed on
   the bench: warn at about 12.0 V under load, shut down gracefully at about 11.0 V.
3. **Graceful shutdown.** At the critical threshold: flush the SD log, turn the LEDs off, and
   stop WiFi, so a BMS cut-off does not catch a write in progress.

## 5a. Compatibility with Node C

Node C runs from its own 12 V battery; its thresholds in `AgroSmart_NodeC/config.h` apply to that battery's
chemistry. If Node C is also moved to LiFePO4, the same review of thresholds applies there.

## 6. Bench checks (Monday)

1. Measure the buck output with no load, then with the ESP32, radio and display connected: 5.0-5.1 V.
2. Measure the battery current in three states: idle, WiFi uploading, pump command being sent. Use a meter in
   series or the INA219.
3. Measure the current of each of the five LEDs at 4.75 V, 5.0 V and 5.25 V (the 5 V rail's tolerance).
4. Compute the average power and update section 4 with the measured numbers.
5. Check the ESP32 survives a brown-out when the supply is dropped slowly to 10 V (boot report appears again,
   no corrupt SD file).
