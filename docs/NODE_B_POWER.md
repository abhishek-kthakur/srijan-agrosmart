# Node B - power from a 12.8 V LiFePO4 battery

Decision: Node B and everything on it (ESP32, radio, SD, sensors, Pico display, indicator lamps) run from one
**12.8 V, 12 Ah LiFePO4 battery**. This page is the power architecture. Figures marked **estimate** come from
the typical/peak currents already used in `HARDWARE_WIRING.md` and must be replaced by measurements on the bench.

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
                                                                                               +--[0.5 A lamp fuse]--> 9 lamps (3-9 V)
 battery + (after main fuse, isolator, TVS) ---[0.5 A buzzer fuse]--> 12 V panel buzzer (only if option B2)
 battery - ------------------------------------ common ground (single star point) ----------------
```

* **5 V rail:** a buck converter (step-down) from the battery to 5 V, rated for at least 3 A and for an input
  well above 14.6 V (30 V or more), preferably synchronous (efficiency 90% or better). Adjust and **check the
  output with a meter (5.0-5.1 V) before connecting the ESP32**. Node C already uses a buck module of the same
  kind (LM2596) for its 5 V.
* **3.3 V rail:** unchanged, from the ESP32 board's own regulator.
* **Lamps:** the nine 16 mm, 3-9 V, 15 mA indicator lamps run from this regulated 5 V rail through their own 0.5 A
  fuse (`NODE_B_INDICATORS_PLAN.md`). They are never connected to the raw battery: its 10-14.6 V swing is outside
  their 3-9 V rating.
* **One common ground:** the battery negative is the single ground point for ESP32, buck converter, lamps
  and the Pico.

## 3. Protection

| Item | Specification | Why |
|---|---|---|
| Main fuse | 2 A (fast or medium), in the battery positive wire within about 15 cm of the battery | the pack can deliver very large currents; a wiring fault must blow the fuse, not the wire |
| Lamp fuse | 0.5 A, 5 x 20 mm fast-acting, on the 5 V rail | a shorted lamp must not drop the supply of the rest of Node B |
| Buzzer fuse | 0.5 A, 5 x 20 mm fast-acting, on the battery branch (12 V buzzer option only) | a shorted buzzer must not drop the battery rail |
| Isolator switch | rated for the load, in the positive wire after the main fuse | safe service and storage |
| Reverse-polarity protection | series diode or P-channel MOSFET on the input | wrong connection on the first install |
| TVS diode | standoff voltage 15 V or higher | charger or solar spikes |
| Wiring | at least 0.5 mm2 (20 AWG) from the battery, ferrules on every screw terminal, strain relief | vibration and loose connections |

The BMS inside the pack protects the cells; it does not protect the wiring. The fuses are the wiring
protection. A BMS over-discharge cut-off switches the whole pack off, so Node B simply loses power: SD writes
in flight could be lost. Section 5 reduces that risk.

## 4. Runtime estimate (to be measured)

Worst-case and typical loads, using the budget in `HARDWARE_WIRING.md` and the lamp plan (nine 16 mm lamps of 15 mA on
the 5 V rail; the 15 mA is the product page's rating, the real current at 5 V is measured on the bench):

| Load | Power at the battery (estimate) |
|---|---|
| 5 V rail at its 0.7 A peak (this already includes 0.09 A for lamps), divided by 85% buck efficiency | about 4.1 W |
| Extra if all nine lamps are lit at 15 mA (0.135 A against the 0.09 A allowance) | about +0.3 W |
| 5 V rail typical, without lamps (0.2-0.3 A, divided by 85% buck efficiency) | about 1.2-1.8 W |
| Lamps typical (about 3.5 lamps' worth lit on average: POWER, HEARTBEAT at half duty, CLOUD SYNC; 0.0525 A x 5 V, divided by 85%) | about 0.3 W |

| Case | Total | Runtime from about 138 Wh usable |
|---|---|---|
| Worst case (peak load, all nine lamps lit) | about 4.4 W | about 31 hours |
| Peak load, typical lamps | about 4.1 W | about 34 hours |
| Typical load, typical lamps | about 1.5-2.1 W | about 66-92 hours (2.7-3.8 days) |

So **a charged pack lasts from about a day and a quarter (worst case) to about three and a half days (typical) without
charging.** For continuous field operation Node B needs a charging source (solar controller with a LiFePO4 profile, or
mains with a LiFePO4 charger), sized from the measured average power.

The **buzzer** adds at most about 30 mA (5 V type) or a similar current at 12 V (12 V panel type) and only while an alarm
sounds and is not silenced, so it is negligible in the runtime table.

Why the lamps run from the regulated 5 V rail: the same lamp current from the 12.8 V battery rail would cost about 2.2 times
the battery power (12.8 V against 5 V divided by the converter efficiency), and a plain 12 V lamp would see up to 14.6 V.

Charging must use a **LiFePO4 profile** (constant voltage about 14.4-14.6 V, no equalise or desulphation
mode intended for lead-acid batteries). Connect Node B to the battery's output terminals, not directly to the
charger.

## 5. What this needs from the firmware

1. **Battery voltage measurement for Node B itself (recommended).** An INA219 current/voltage sensor on I2C
   bus 0 (address 0x40, which is free on that bus; the PCA9685 at the same address is on bus 1) placed in the
   battery positive wire measures voltage and current. It gives: a low-battery indication (the FAULT lamp and the log), the real consumption
   for sizing the charger, and a way to verify this page's estimates on Monday. Node C already uses the same
   chip and library.
2. **Thresholds written for another chemistry must be revisited.** `BATTERY_LOW_VOLTAGE` (11.2 V) and
   `BATTERY_RECOVERY_VOLTAGE` (11.8 V) are lead-acid-style values; for LiFePO4 11.2 V is close to empty, so a
   warning at that point leaves little time. Suggested starting points for Node B's own pack, to be confirmed on
   the bench: warn at about 12.0 V under load, shut down gracefully at about 11.0 V.
3. **Graceful shutdown.** At the critical threshold: flush the SD log, turn the lamps off, and
   stop WiFi, so a BMS cut-off does not catch a write in progress.

## 5a. Compatibility with Node C

Node C runs from its own 12 V battery; its thresholds in `AgroSmart_NodeC/config.h` apply to that battery's
chemistry. If Node C is also moved to LiFePO4, the same review of thresholds applies there.

## 6. Bench checks (Monday)

1. Measure the buck output with no load, then with the ESP32, radio and display connected: 5.0-5.1 V.
2. Measure the battery current in three states: idle, WiFi uploading, pump command being sent. Use a meter in
   series or the INA219.
3. Measure the current of one lamp of each colour at 4.75 V, 5.0 V and 5.25 V (the 5 V rail's tolerance).
4. Compute the average power and update section 4 with the measured numbers.
5. Check the ESP32 survives a brown-out when the supply is dropped slowly to 10 V (boot report appears again,
   no corrupt SD file).
