# Node B - industrial panel indicators: plan

Status: **decided** to replace the three RGB LEDs with panel-mount indicator lamps. Items marked
**DEFAULT** are proposals the team can change; everything else follows from them.

## 1. Why and what stays

Labelled panel lamps in standard colours read as status signals; a mixed-colour RGB LED does not. The
colour meanings follow IEC 60204-1 / IEC 60073 (secondary sources: PLCtalk and Industrial Monitor Direct;
check the published standard before quoting wording):

| Colour | Meaning on a machine panel |
|---|---|
| Red | emergency or dangerous condition |
| Yellow / amber | abnormal condition, monitor or intervene |
| Green | normal condition |
| Blue | mandatory operator action (for example a reset) |
| White | confirmation or monitoring (for example power present) |

Stays: the PCA9685 I2C driver on I2C-1 (address 0x40), the health snapshot as the source of every state, and
the PC-tested pure-logic structure. Changes: what is wired to the PCA9685 outputs and how states are encoded.

## 2. Lamp set (DEFAULT: 7 lamps + 1 button)

| # | Label | Colour | Driven by | Behaviour |
|---|---|---|---|---|
| 1 | POWER | white | rail, no firmware | on whenever the lamp supply is present |
| 2 | SYSTEM OK | green | PCA9685 ch 0 | steady when nothing is wrong |
| 3 | WARNING | amber | ch 1 | steady = warning (low heap, SD, low battery, a node stale); slow flash = operator stop latched |
| 4 | FAULT | red | ch 2 | steady = system fault; fast flash = pump/actuator hardware fault (Node C) |
| 5 | RADIO | blue | ch 3 | steady = Node A and Node C both heard; slow flash = only one; off = none heard yet |
| 6 | CLOUD | white | ch 4 | steady = WiFi up; off = WiFi down |
| 7 | PUMP | green | ch 5 | steady = pump running |
| - | LAMP TEST | push button | GPIO 25 | held = every lamp on |

Rules: only one of SYSTEM OK / WARNING / FAULT is steady-on at a time (priority fault > warning > ok); the
flash patterns are a secondary code, never the only way to see an abnormal state, because WARNING and FAULT
are always lit when something is wrong. Flash timing is reused from the tested engine: slow = 1 Hz
(600 ms on / 400 ms off), fast = 4 Hz (100 ms on / 150 ms off). No breathing, no dimming: lamps are on or off.

## 3. Hardware

### 3.1 Driver stage (one per firmware-driven lamp, six in total)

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
  0.5 A. A 2N7000-class part is enough for lamps under 100 mA. A ULN2003 driver board is an acceptable alternative.
* The PCA9685 powers up with all outputs off, and the pull-downs keep the gates low until firmware runs.
* **Output polarity:** with this stage, channel HIGH = lamp on (`LAMP_ACTIVE_HIGH 1`). This removes the old
  "common-anode or common-cathode" question entirely.

### 3.2 Power

* **DEFAULT lamp voltage: 12 V DC** (the common stock voltage for 22 mm LED lamps). It can be 24 V or 5 V
  instead: only the lamp rating and the supply change, not the circuit or the firmware.
* Budget: lamps x current each. Seven lamps at 20-30 mA is 0.14-0.21 A at 12 V. Take the real figure from the
  lamp datasheet.
* Source: a separate 12 V DC adapter of at least 0.5 A with its own 500 mA fuse. A boost converter from the 5 V
  rail is possible but takes about 0.4 A from the 2 A budget the rest of Node B needs; not recommended.
* All grounds meet at one point (ESP32, 5 V supply, 12 V supply). The POWER lamp is wired straight to the 12 V
  rail so it shows the rail is present even if the firmware is dead.
* Add reverse-polarity protection (series diode) on the 12 V input.

### 3.3 Mechanical and wiring

* Lamp cut-out per the chosen lamp's datasheet (22 mm lamps normally need a bore of about 22.3 mm); check the
  enclosure wall thickness and the lamp's IP rating before drilling.
* One engraved or printed legend per lamp and for the button, with the exact labels in section 2.
* Driver board inside the enclosure on a terminal strip; twisted pair per lamp; keep lamp wiring away from the
  LoRa antenna cable and the Pico serial cable.
* Single-colour lamps need no resistors on our side; confirm in the datasheet that the lamp has its own.

### 3.4 Bill of materials (specifications, not part numbers)

| Qty | Item |
|---|---|
| 2 | white 22 mm LED panel lamp, 12 V DC (POWER, CLOUD) |
| 2 | green 22 mm LED panel lamp, 12 V DC (SYSTEM OK, PUMP) |
| 1 | amber 22 mm LED panel lamp, 12 V DC (WARNING) |
| 1 | red 22 mm LED panel lamp, 12 V DC (FAULT) |
| 1 | blue 22 mm LED panel lamp, 12 V DC (RADIO) |
| 1 | momentary push button, panel mount (LAMP TEST) |
| 6 | logic-level N-channel MOSFET, 100 ohm gate resistor, 100 kohm gate pull-down |
| 1 | 12 V DC adapter, at least 0.5 A, with 500 mA fuse and reverse-polarity diode |
| 1 | terminal strip / small driver board, ferrules, twisted pair |
| 8 | legend plates |

## 4. Firmware

### 4.1 Design

* New pure-logic module `lamp_logic.h/.cpp` replaces the colour rules of `led_logic`: the same inputs (the
  `LedInputs` structure), a table of lamp states (steady, slow flash, fast flash, off), the priority rules of
  section 2, a lamp-test override and a boot lamp test. No colours, no PWM levels, no polarity.
* `led_task.cpp` keeps the I2C and PCA9685 handling, but writes only full-on or full-off per used channel
  and reads the LAMP TEST button (GPIO 25, internal pull-up, 30 ms debounce).
* **Profile switch:** `INDICATOR_PROFILE` in `config.h`: `PANEL` (default) or `RGB_BENCH` (the current code,
  kept only so the breadboard works until the lamps arrive). Once the panel is verified, the RGB profile and
  `led_logic.*` are deleted (a separate commit).
* Lamp test: all lamps on for 2 s at boot, and on every press of LAMP TEST while held.
* Pin map: `LAMP_TEST_PIN 25` added to `pins.h` and to the pin test, the wiring page and the bring-up sketch.

### 4.2 Fail-safe notes

* If the ESP32 freezes, the PCA9685 keeps its last output. The existing task watchdog and controlled reboot
  (the LED task writes every output off when it starts) cover freezes that the watchdog can detect, and the POWER lamp is
  independent of firmware. A hardware watchdog that releases the PCA9685 output-enable pin on a hang is
  possible later, but is not part of this change.
* The state is recomputed and rewritten every 50 ms, so a transient I2C error clears itself.

### 4.3 Tests (all on the PC)

1. Every row of the section 2 table: given the inputs, the expected lamp pattern.
2. Priority: fault beats warning beats OK; SYSTEM OK is never on together with WARNING or FAULT.
3. Flash timing: slow and fast patterns have the documented on/off times.
4. Lamp test and boot test turn every firmware-driven lamp on.
5. Output levels are only 0 or full scale; each channel number is unique and within 0 to 15.
6. Pin test: GPIO 25 is unique and free; wiring page lists it.

## 5. Work plan and gates

| Step | What | Who | Gate (done when) |
|---|---|---|---|
| 1 | Team confirms lamp set, lamp voltage and part sizes (section 2, 3.2) | team | list agreed |
| 2 | Order lamps, button, MOSFET parts, 12 V supply, legends | team | parts ordered |
| 3 | `lamp_logic` + tests + profile switch + `led_task` changes + pin test | firmware | host tests pass, all variants build |
| 4 | Update bring-up sketch: step through each lamp, read the button | firmware | builds, steps documented |
| 5 | Update wiring page, file map, README | firmware | include check and pin tests pass |
| 6 | Breadboard the driver stage on one lamp, then all six | team | bring-up sketch lights each lamp in turn |
| 7 | Bench acceptance (section 6) | team | checklist signed |
| 8 | Remove the RGB profile and `led_logic` | firmware | clean build, tests pass |

Steps 3 to 5 do not need the hardware and can be done now; they leave the RGB profile working for Monday.

## 6. Bench acceptance checklist

1. 12 V applied: POWER lit, all other lamps off, ESP32 off.
2. ESP32 boots: all lamps on for about 2 s, then the normal state.
3. Healthy system: SYSTEM OK steady, WARNING and FAULT off.
4. Pull the SD card: WARNING steady within one health cycle.
5. Disconnect WiFi: CLOUD off.
6. Node A and Node C alive: RADIO steady; one of them silent: slow flash.
7. Press the emergency stop on the Pico: WARNING slow flash.
8. Pump running: PUMP steady.
9. Hold LAMP TEST: every lamp on; release: back to normal.
10. Remove the ESP32 power only (12 V still on): POWER stays lit and every other lamp goes off (the gate pull-downs).

## 7. Open points

* Final lamp voltage and exact current per lamp (from the datasheet).
* Label wording and language on the legends.
* Whether to add the hardware watchdog on the PCA9685 output-enable (section 4.2).
* Whether the Pico display should also show the lamp states (not planned).
