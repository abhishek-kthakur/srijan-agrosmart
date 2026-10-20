# Node B - industrial panel indicators: plan

Status: **decided** to replace the three RGB LEDs with panel-mount indicator lamps with a fixed functional
colour code. Items marked **DEFAULT** are proposals the team can still change.

## 1. Colour code

One colour always means one kind of condition. The meanings follow IEC 60204-1 / IEC 60073 (secondary
sources: PLCtalk and Industrial Monitor Direct; check the published standard before quoting exact wording).

| Colour | Meaning on this panel | Lamps |
|---|---|---|
| **Red** | fault, emergency or dangerous condition: act now | FAULT, E-STOP, PUMP FAULT |
| **Amber** | abnormal condition or warning: monitor, intervene soon | WARNING |
| **Green** | normal, healthy, running | SYSTEM OK, PUMP RUN, NODE A LINK, NODE C LINK, CLOUD |
| **White** | confirmation that a supply or function is present | POWER |
| **Blue** | an operator action is required (for example a reset) | none today, reserved |

Rules that go with the code:

1. **Steady only.** A lit lamp means the condition is present; an unlit lamp means it is not. No flashing or
   dimming, so no meaning hides in a pattern. (Flash codes need a way to acknowledge an alarm, which Node B
   does not have.)
2. **Red separates faults from the operator's own stop.** FAULT is the general lamp and lights for any system fault
   and for any pump fault (PUMP FAULT always implies FAULT). E-STOP is separate: it shows that the operator's
   emergency stop is latched, which is a deliberate state and not a fault.
3. **One colour per lamp, always.** A lamp never changes colour, so an unlit lamp is never confused with a
   different state.
4. **New lamps follow the table.** A new lamp takes the colour of the meaning in column 2, or the table is
   changed first.

## 2. Lamp set (DEFAULT: 10 lamps + 1 button)

Arranged on the panel in three labelled groups:

| Group | # | Label | Colour | Lit when | Source |
|---|---|---|---|---|---|
| STATUS | 1 | POWER | white | the lamp supply is present | hardwired to the 12 V rail |
| STATUS | 2 | SYSTEM OK | green | no fault and no warning | PCA9685 ch 0 |
| STATUS | 3 | WARNING | amber | low heap, SD problem, pump-node battery low, or a node heard earlier but silent now | ch 1 |
| STATUS | 4 | FAULT | red | any system fault or a pump/actuator fault | ch 2 |
| PUMP | 5 | E-STOP | red | the operator emergency stop is latched | ch 3 |
| PUMP | 6 | PUMP RUN | green | the pump is running | ch 4 |
| PUMP | 7 | PUMP FAULT | red | pump-node hardware fault (welded relay, leaking valve, ...) | ch 5 |
| LINKS | 8 | NODE A LINK | green | Node A heard recently | ch 6 |
| LINKS | 9 | NODE C LINK | green | Node C heard recently | ch 7 |
| LINKS | 10 | CLOUD | green | WiFi up | ch 8 |
| - | - | LAMP TEST | push button | held: every lamp lit | GPIO 25 |

Logic (priority order, evaluated every 50 ms):

* FAULT = any system fault **or** pump/actuator fault.
* WARNING = low heap **or** SD warning **or** pump-node battery low **or** a node heard earlier but silent now.
* SYSTEM OK = not FAULT and not WARNING.
* A node never heard since boot lights neither its LINK lamp nor WARNING (so power-up does not raise false warnings).
* E-STOP, PUMP RUN, PUMP FAULT, NODE A LINK, NODE C LINK and CLOUD each follow their own input only.

## 3. Hardware

### 3.1 Driver stage (one per firmware-driven lamp, nine in total)

```
 V_LAMP (+12 V DC) ----+---- lamp (+)
                       |
                       lamp has a built-in series resistor / driver
                       |
 lamp (-) ------------ drain  N-MOSFET (logic level)
 PCA9685 channel -----[100 ohm]--- gate
                      gate --[100 kohm]-- GND        (lamp stays off while the ESP32 boots)
 source ------------------------------ GND (common with the ESP32 ground)
```

* Lamps are driven low-side so the PCA9685 only switches a gate, not the lamp current. Check the PCA9685
  per-pin current limit in its datasheet; this stage keeps every output far below it.
* MOSFET: logic-level N-channel with gate threshold below 2 V at 3.3 V drive and a drain-current rating of at least
  0.5 A. A 2N7000-class part is enough for lamps under 100 mA. A ULN2003 driver board (8 channels) is an
  acceptable alternative for the nine lamps.
* The PCA9685 powers up with all outputs off, and the pull-downs keep the gates low until firmware runs.
* **Output polarity:** with this stage, channel HIGH = lamp on (`LAMP_ACTIVE_HIGH 1`). This removes the old
  "common-anode or common-cathode" question entirely.

### 3.2 Power

* **DEFAULT lamp voltage: 12 V DC** (the common stock voltage for 22 mm LED lamps). It can be 24 V or 5 V
  instead: only the lamp rating and the supply change, not the circuit or the firmware.
* Budget: lamps x current each. Ten lamps at 20-30 mA is 0.2-0.3 A at 12 V. Take the real figure from the
  lamp datasheet.
* Source: a separate 12 V DC adapter of at least 0.5 A with its own 500 mA fuse. A boost converter from the 5 V
  rail is possible but takes about 0.7 A from the 2 A budget the rest of Node B needs; not recommended.
* All grounds meet at one point (ESP32, 5 V supply, 12 V supply). The POWER lamp is wired straight to the 12 V
  rail so it shows the rail is present even if the firmware is dead.
* Add reverse-polarity protection (series diode) on the 12 V input.

### 3.3 Mechanical and wiring

* Lamp cut-out per the chosen lamp's datasheet (22 mm lamps normally need a bore of about 22.3 mm); check the
  enclosure wall thickness and the lamp's IP rating before drilling.
* One engraved or printed legend per lamp and for the button, with the exact labels in section 2, and the three
  group headings STATUS, PUMP and LINKS.
* Driver board inside the enclosure on a terminal strip; twisted pair per lamp; keep lamp wiring away from the
  LoRa antenna cable and the Pico serial cable.
* Single-colour lamps need no resistors on our side; confirm in the datasheet that the lamp has its own.

### 3.4 Bill of materials (specifications, not part numbers)

| Qty | Item |
|---|---|
| 1 | white 22 mm LED panel lamp, 12 V DC (POWER) |
| 5 | green 22 mm LED panel lamp, 12 V DC (SYSTEM OK, PUMP RUN, NODE A LINK, NODE C LINK, CLOUD) |
| 1 | amber 22 mm LED panel lamp, 12 V DC (WARNING) |
| 3 | red 22 mm LED panel lamp, 12 V DC (FAULT, E-STOP, PUMP FAULT) |
| 1 | momentary push button, panel mount (LAMP TEST) |
| 9 | logic-level N-channel MOSFET, 100 ohm gate resistor, 100 kohm gate pull-down |
| 1 | 12 V DC adapter, at least 0.5 A, with 500 mA fuse and reverse-polarity diode |
| 1 | terminal strip / small driver board, ferrules, twisted pair |
| 11 | legend plates (10 lamps + the button) and 3 group headings |

## 4. Firmware

### 4.1 Design

* New pure-logic module `lamp_logic.h/.cpp` replaces the colour rules of `led_logic`: the same inputs (the
  `LedInputs` structure), the section 2 rules, a lamp-test override and a boot lamp test. Nine lamp outputs, each
  on or off. No colours, no patterns, no PWM levels, no polarity.
* `led_task.cpp` keeps the I2C and PCA9685 handling, but writes only full-on or full-off per used channel
  and reads the LAMP TEST button (GPIO 25, internal pull-up, 30 ms debounce).
* **Profile switch:** `INDICATOR_PROFILE` in `config.h`: `PANEL` (default) or `RGB_BENCH` (the current code,
  kept only so the breadboard works until the lamps arrive). Once the panel is verified, the RGB profile and
  `led_logic.*` are deleted (a separate commit).
* Lamp test: all lamps on for 2 s at boot, and on every press of LAMP TEST while held.
* Pin map: `LAMP_TEST_PIN 25` added to `pins.h` and to the pin test, the wiring page and the bring-up sketch.
* New input: "a node heard earlier but silent now" is already available (`node_a_seen`, `node_c_seen` and the
  alive flags), so no new data is needed from the other tasks.

### 4.2 Fail-safe notes

* If the ESP32 freezes, the PCA9685 keeps its last output. The existing task watchdog and controlled reboot
  (the LED task writes every output off when it starts) cover freezes that the watchdog can detect, and the
  POWER lamp is independent of firmware. A hardware watchdog that releases the PCA9685 output-enable pin on a
  hang is possible later, but is not part of this change.
* The state is recomputed and rewritten every 50 ms, so a transient I2C error clears itself.

### 4.3 Tests (all on the PC)

1. Every row of the section 2 table: given the inputs, the expected lamp states.
2. Priority: FAULT lights on any system or actuator fault; SYSTEM OK is never lit together with WARNING or FAULT.
3. A node never heard since boot lights nothing; heard then silent lights WARNING and turns its LINK lamp off.
4. Lamp test and boot test turn every firmware-driven lamp on.
5. Output levels are only 0 or full scale; each channel number is unique and within 0 to 15.
6. Colour-code consistency: PUMP FAULT is never lit without FAULT; E-STOP alone does not light FAULT.
7. Pin test: GPIO 25 is unique and free; the wiring page lists it.

## 5. Work plan and gates

| Step | What | Who | Gate (done when) |
|---|---|---|---|
| 1 | Team confirms lamp set, lamp voltage and part sizes (sections 2, 3.2) | team | list agreed |
| 2 | Order lamps, button, MOSFET parts, 12 V supply, legends | team | parts ordered |
| 3 | `lamp_logic` + tests + profile switch + `led_task` changes + pin test | firmware | host tests pass, all variants build |
| 4 | Update bring-up sketch: step through each lamp, read the button | firmware | builds, steps documented |
| 5 | Update wiring page, file map, README | firmware | include check and pin tests pass |
| 6 | Breadboard the driver stage on one lamp, then all nine | team | bring-up sketch lights each lamp in turn |
| 7 | Bench acceptance (section 6) | team | checklist signed |
| 8 | Remove the RGB profile and `led_logic` | firmware | clean build, tests pass |

Steps 3 to 5 do not need the hardware and can be done now; they leave the RGB profile working for Monday.

## 6. Bench acceptance checklist

1. 12 V applied, ESP32 off: POWER lit, every other lamp off.
2. ESP32 boots: all lamps on for about 2 s, then the normal state.
3. Healthy system: SYSTEM OK lit; WARNING, FAULT, E-STOP and PUMP FAULT off.
4. Pull the SD card: WARNING lit within one health cycle and SYSTEM OK off.
5. Disconnect WiFi: CLOUD off.
6. Node A and Node C alive: both LINK lamps lit; silence one after it has been heard: its lamp off and WARNING lit.
7. Press the emergency stop on the Pico: E-STOP lit; release it: E-STOP off.
8. Pump running: PUMP RUN lit.
9. Force an actuator fault: PUMP FAULT and FAULT both lit.
10. Hold LAMP TEST: every lamp lit; release: back to normal.
11. Remove the ESP32 power only (12 V still on): POWER stays lit and every other lamp goes off (the gate pull-downs).

## 7. Open points

* Final lamp voltage and exact current per lamp (from the datasheet).
* Label wording and language on the legends.
* Whether to add the hardware watchdog on the PCA9685 output-enable (section 4.2).
* Whether blue should be used later for a "reset needed" lamp (reserved, section 1).
* Whether the Pico display should also show the lamp states (not planned).
