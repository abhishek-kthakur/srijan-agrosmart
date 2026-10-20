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
 battery + -[main fuse]-[isolator switch]-[TVS]-+-[buck 12.8 V -> 5 V, >= 3 A]--- 5 V rail ---+--> ESP32 VIN
 (BMS output)                                    |                                              +--> SD module, Pico VSYS
                                                 +-[small buck -> 6.0 V]-[0.5 A fuse]--- 6 V lamp rail --> lamps (6 V)
 battery - ------------------------------------ common ground (single star point) ----------------
```

* **5 V rail:** a buck converter (step-down) from the battery to 5 V, rated for at least 3 A and for an input
  well above 14.6 V (30 V or more), preferably synchronous (efficiency 90% or better). Adjust and **check the
  output with a meter (5.0-5.1 V) before connecting the ESP32**. Node C already uses a buck module of the same
  kind (LM2596) for its 5 V.
* **3.3 V rail:** unchanged, from the ESP32 board's own regulator.
* **Lamps:** DEFAULT a dedicated **6.0 V lamp rail** from a second, small adjustable buck converter, with its
  own 0.5 A fuse (for the candidate 6 V lamp, `NODE_B_INDICATORS_PLAN.md` section 3.2a). Adjust it with a meter
  before any lamp is connected. If 5 V lamps are chosen instead, they use the 5 V rail and no second converter is
  needed. The lamps are never connected to the raw battery: its 10-14.6 V swing is outside the documented range
  of many 12 V lamps.
* **One common ground:** the battery negative is the single ground point for ESP32, buck converter, lamps
  and the Pico.

## 3. Protection

| Item | Specification | Why |
|---|---|---|
| Main fuse | 2 A (fast or medium), in the battery positive wire within about 15 cm of the battery | the pack can deliver very large currents; a wiring fault must blow the fuse, not the wire |
| Lamp fuse | 0.5 A, on the lamp rail | a shorted lamp must not drop the supply of the rest of Node B |
| Isolator switch | rated for the load, in the positive wire after the main fuse | safe service and storage |
| Reverse-polarity protection | series diode or P-channel MOSFET on the input | wrong connection on the first install |
| TVS diode | standoff voltage 15 V or higher | charger or solar spikes |
| Wiring | at least 0.5 mm2 (20 AWG) from the battery, ferrules on every screw terminal, strain relief | vibration and loose connections |

The BMS inside the pack protects the cells; it does not protect the wiring. The fuses are the wiring
protection. A BMS over-discharge cut-off switches the whole pack off, so Node B simply loses power: SD writes
in flight could be lost. Section 5 reduces that risk.

## 4. Runtime estimate (to be measured)

Worst-case and typical loads, using the budget in `HARDWARE_WIRING.md` and the lamp plan (6 V lamps of about
20 mA on their own 6.0 V rail, eight controlled lamps plus POWER; the lamp current is the product page's
unverified figure):

| Load | Power at the battery (estimate) |
|---|---|
| 5 V rail at its peak without lamps (0.7 A budget minus its 0.09 A lamp allowance = 0.61 A), divided by 85% buck efficiency | about 3.6 W |
| 6 V lamp rail, all nine lamps lit (0.18 A x 6 V, divided by 90% buck efficiency) | about 1.2 W |
| 5 V rail typical, without lamps (0.2-0.3 A, divided by 85% buck efficiency) | about 1.2-1.8 W |
| Lamps typical (about 3.5 lamps' worth lit on average: POWER, HEARTBEAT at half duty, CLOUD SYNC; 0.07 A x 6 V, divided by 90%) | about 0.5 W |

| Case | Total | Runtime from about 138 Wh usable |
|---|---|---|
| Worst case (peak load, all nine lamps lit) | about 4.8 W | about 29 hours |
| Peak load, typical lamps | about 4.1 W | about 34 hours |
| Typical load, typical lamps | about 1.7-2.3 W | about 60-81 hours (2.5-3.4 days) |

So **a charged pack lasts from about a day (worst case) to about three days (typical) without charging.** For
continuous field operation Node B needs a charging source (solar controller with a LiFePO4 profile, or mains with
a LiFePO4 charger), sized from the measured average power.

**With lamp B (3-9 V, 6 mm, 10 mA) on the 5 V rail** (no second converter): all nine lamps lit are 0.09 A, which is
already inside the 0.7 A peak budget, so the worst case is about 4.1 W (about 34 hours). Typical lamps (about 3.5 lamps'
worth at 10 mA, 5 V, divided by 85%) are about 0.2 W, so the typical total is about 1.4-2.0 W, about 69-99 hours
(2.9-4.1 days). These figures use the page's 10 mA rating; the real current at 5 V is measured on the bench.

**With the 16 mm lamp of the same family (15 mA) on the 5 V rail:** all nine lamps lit are 0.135 A, 0.045 A above the
allowance already inside the 0.7 A peak budget, so the worst case is about 4.4 W (about 31 hours). Typical lamps (about
3.5 lamps' worth at 15 mA, divided by 85%) are about 0.3 W, so the typical total is about 1.5-2.1 W, about 66-92 hours
(2.7-3.8 days). A mixed panel (two 16 mm, seven 12 mm) lies between the two cases.

Why the lamps run from a regulated low-voltage rail: the same lamp current from a 12.8 V rail costs about 1.9 times the
battery power (12.8 V against 6 V divided by the converter efficiency). Lit lamps are still a visible share of a battery
budget, which is why low-current lamps matter (small 8-12 mm types usually draw about 10-20 mA; check the
datasheet).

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
3. Measure the current of one lamp at 5.7 V and at 6.3 V (the 6 V lamp rail, plus or minus 5%).
4. Compute the average power and update section 4 with the measured numbers.
5. Check the ESP32 survives a brown-out when the supply is dropped slowly to 10 V (boot report appears again,
   no corrupt SD file).
