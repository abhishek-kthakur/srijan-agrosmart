# Node B - industrial panel indicators: plan (revision 4, lamp purchase decided)

Status: **decided**. The three RGB LEDs are replaced by **nine 16 mm metal panel indicator lamps (3-9 V, 15 mA)** with a
fixed functional colour code, on the regulated 5 V rail of Node B's 12.8 V LiFePO4 power system (`NODE_B_POWER.md`).
The lamps are being purchased; the complete bill of materials is in section 3.5. Items marked **TO CONFIRM** need a
bench check or a datasheet value before the panel is drilled.

## 0. History: what changed in revisions 3 and 4

| Review finding | Resolution |
|---|---|
| Lamp functions must match the eight diagnostic channels in the original brief | The baseline is now those eight functions plus a hardwired POWER lamp (section 2). The extra lamps of revision 2 (node links, pump fault, ...) are an optional expansion. **TO CONFIRM:** the eight functions as written in section 2 are taken from the review; they are not present in this repository |
| A "12-24 V" lamp is not guaranteed to work from 10 V to 14.6 V | The lamps no longer connect to the raw battery. Final: **3-9 V lamps on the regulated 5 V rail** (section 3.2) |
| Lamp size and part (revision 4) | Final: **16 mm, 3-9 V, 15 mA**, chosen for visual clarity; alternatives and why they were dropped are in section 3.2 |
| ULN2003 has 7 channels, not 8 | Corrected. Driver options re-stated with real channel counts (section 3.1) |
| Gate threshold voltage is not enough to pick a MOSFET | Specified by guaranteed on-resistance at 2.5 V gate drive (section 3.1) |
| PCA9685 output mode and reset behaviour undocumented | Documented, with bring-up tests (section 3.3) |
| Automatic boot lamp test conflicts with the lamp meanings | Removed. Lamp test is operator-initiated, press and hold (section 4.2) |
| CLOUD must mean cloud sync, not WiFi | Now "last successful Supabase communication within a timeout" (section 2) |
| E-STOP overstates a safety function | Renamed STOP ACTIVE and moved to the optional expansion; it is not a safety circuit |
| PUMP RUN overstates what the gateway knows | Defined as "pump running as reported by Node C" (section 2) |
| Optional PWM dimming contradicts steady binary lamps | Removed from the specification |
| BOM and acceptance tests out of date | Updated (sections 3.5 and 6) |

## 1. Colour code

One colour always means one kind of condition. The meanings follow IEC 60204-1 / IEC 60073 (secondary
sources: PLCtalk and Industrial Monitor Direct; check the published standard before quoting exact wording).

| Colour | Meaning on this panel | Lamps |
|---|---|---|
| **Red** | fault or alert: act now | FAULT, SECURITY |
| **Amber** | warning, abnormal but not yet a fault | BUFFER / SD |
| **Green** | normal, healthy, running | HEARTBEAT, CLOUD SYNC, IRRIGATION |
| **White** | confirmation or monitoring: a function is present or active | POWER, LORA TRAFFIC, RAIN LOCK |
| **Blue** | an operator action is required (a reset) | none today, reserved |

Rules:

1. **Steady lamps show a state; two lamps show an event.** HEARTBEAT blinks (that is its function) and LORA
   TRAFFIC pulses on each packet. Every other lamp is steady: lit means the condition is present, unlit means
   it is not. No flash codes carry hidden meaning.
2. **One colour per lamp, always.**
3. **New lamps follow the table.** A new lamp takes the colour of its meaning, or the table is changed first.
4. **Nothing on the panel claims a safety function.** No lamp is labelled or coloured as if it were an
   emergency-stop circuit.

## 2. Lamp set (baseline: 8 controlled lamps + 1 hardwired)

| # | Label | Colour | PCA9685 channel | Lit when |
|---|---|---|---|---|
| 1 | POWER | white | none (hardwired) | the lamp supply is present |
| 2 | HEARTBEAT | green | 0 | blinks at 1 Hz (500 ms on / 500 ms off) while the LED task runs **and** the health monitor reports every task alive; stays off or frozen otherwise |
| 3 | LORA TRAFFIC | white | 1 | pulses for 100 ms on each valid packet received or sent |
| 4 | CLOUD SYNC | green | 2 | the last successful Supabase communication is newer than `CLOUD_OK_TIMEOUT_MS` (DEFAULT 25 minutes = two node-health periods of 10 minutes plus margin); dark otherwise |
| 5 | IRRIGATION | green | 3 | Node C reports the pump running (and Node C was heard recently) |
| 6 | RAIN LOCK | white | 4 | the latest irrigation decision was blocked by the rain lock |
| 7 | BUFFER / SD | amber | 5 | the SD card is missing or critically full, or the cloud upload queue is at least 80% full |
| 8 | FAULT | red | 6 | a hardware or battery fault: an I2C bus or sensor fault, LoRa radio offline, heap critical, a stale task, Node C actuator fault, or Node C battery gate closed |
| 9 | SECURITY | red | 7 | an authenticated-link frame was rejected (bad authentication or replay) within the last 10 minutes; needs `SRIJAN_ENABLED 1`, otherwise it can never light |

The SD fault is shown only by BUFFER / SD, not by FAULT, so each condition is identifiable on its own lamp.

What the lamps prove, so the panel does not overstate:

* **HEARTBEAT** shows that firmware is executing and the watchdog is satisfied. A frozen ESP32 stops the
  blinking, so the lamp stays lit or dark and is visibly not blinking.
* **IRRIGATION** shows the pump state *reported by Node C*; Node B has no pump sensor of its own. The
  report comes from Node C's own status, which Node C derives from its relay state.
* **CLOUD SYNC** shows end-to-end communication with Supabase, not just a WiFi association.
* **SECURITY** is a heuristic: rejected frames can also come from a mis-keyed node; the log has the detail.

### Optional expansion (only if the team explicitly wants a larger panel)

| Label | Colour | Lit when | Note |
|---|---|---|---|
| SYSTEM OK | green | no fault and no warning | an overall "all healthy" lamp |
| NODE A LINK | green | Node A heard recently | |
| NODE C LINK | green | Node C heard recently | |
| STOP ACTIVE | amber | the operator stop from the Pico is latched | a software inhibit of automatic irrigation, **not** a safety emergency stop |

Each added lamp needs one more driver channel and one more panel position; the PCA9685 has 16 channels.

### Lamp test button

LAMP TEST (momentary, GPIO 25, internal pull-up): while held, every controlled lamp is lit. It affects only the
lamps: it never changes pump, relay or stop behaviour.

## 3. Hardware

### 3.1 Driver stage

The PCA9685 (VCC 3.3 V) must not drive lamps directly. One switch per lamp, low-side:

```
 lamp supply (+5 V) ---- lamp (+)        (lamp has a built-in series resistor)
 lamp (-) ------------- drain  N-MOSFET
 PCA9685 channel ----[100 ohm]---- gate
                      gate --[100 kohm]-- GND
 source ------------------------------ GND
```

| Option | Channels | Verdict |
|---|---|---|
| Discrete N-MOSFETs (DEFAULT) | one per lamp | no voltage drop, simplest to qualify; 8 devices for the baseline |
| ULN2803A | 8 | enough for the 8 baseline lamps; **not** for the expanded panel |
| ULN2003A | 7 | not enough, do not use |
| Two ULN2803A | 16 | enough for the expansion |

Darlington arrays drop roughly 0.7 to 1 V when conducting (check the datasheet at the lamp current). On a 5 V
lamp that is about a fifth of the voltage and visibly dims it, so with 5 V lamps use MOSFETs. With 12 V lamps the drop matters less.

**MOSFET specification (not a threshold voltage alone):**

* N-channel, drain-source rating at least 20 V.
* Guaranteed on-resistance at **Vgs = 2.5 V**, drain current 100 mA: 1 ohm or less. (At 20 mA a 1 ohm part drops
  20 mV, which is negligible.)
* Drain current rating at least 0.5 A. Small SOT-23 or TO-92 parts are fine.
* Confirm on the datasheet; do not rely on "logic level" in a part description.

### 3.2 Lamp decision and supply

**Final choice:** nine **16 mm metal LED indicator lamps, 3-9 V, 15 mA, IP65, 16 mm mounting hole** (Robu product
family SKU 1364598 for the red one; one product page per colour; brand "Generic", no manufacturer part number),
all on the regulated 5 V rail through a 0.5 A fuse.

* **Why 5 V is correct:** the lamp's rated range of 3 to 9 V contains 5 V (4.75-5.25 V with the rail's tolerance). No
  second converter is needed and the lamps never see the raw 10-14.6 V battery.
* **Current:** nine lamps lit are at most 0.135 A (9 x 15 mA), well inside the 0.5 A lamp fuse and the 3 A buck converter.
* **Why 16 mm:** the larger lit area is clearly more visible than 6, 8 or 12 mm types, so each lamp carries more
  weight on the panel.
* **Risk (TO CONFIRM on arrival):** the page does not say at what voltage 15 mA applies. A 3-9 V lamp with a built-in
  resistor draws less at 5 V than at its top voltage, and white versions are dimmer than red. Qualification step: on
  arrival, measure every colour at 4.75, 5.0 and 5.25 V (current and brightness, indoors and in daylight) before
  drilling the panel.
* **No manufacturer datasheet:** same limitation as any generic lamp; the qualification measurements are the datasheet.
  For a production build the same function can be met by a branded lamp (the APEM Q8 series has a datasheet, at several
  times the price and with a 12 V rating), which would need a regulated 12 V branch.

Options considered and dropped:

| Option | Reason dropped |
|---|---|
| 30 mm AD16-30DS, 6 V, 53 rupees | needs a 6.0 V rail from a second buck converter, about 150 x 150 mm of panel and 54 mm depth, no stated voltage tolerance |
| 6, 8 and 12 mm lamps of the same 3-9 V family (88-108 rupees) | smaller and less prominent; 16 mm chosen for clarity |
| 10-24 V lamps (8 and 12 mm) | need at least 10 V; would not light from 5 V |
| Raw battery rail | 10-14.6 V swing is outside the documented range of many 12 V lamps |
| Mixed 16 mm / 12 mm panel | one size for all keeps the panel and the spares simple |

### 3.3 PCA9685 configuration and reset behaviour

* Output mode: **totem-pole** (the firmware sets this at start-up), so a channel drives the gate HIGH or LOW; no
  gate pull-up is needed.
* Output polarity: channel HIGH = lamp on.
* Output-enable (OE#): check that your breakout board ties it low (it normally does), so outputs are always enabled.
* On power-up or reset all outputs are off (datasheet default; confirmed by bench steps 3 and 4); the 100 kohm gate pull-downs keep the MOSFETs off while the ESP32
  boots, while its 3.3 V is absent, and if the PCA9685 is unpowered.
* If the ESP32 freezes, the PCA9685 keeps its last output, so lamps hold their last state; that is why
  HEARTBEAT blinks from software: it visibly stops. A hardware supervisor that drives OE# high on a hang is
  possible later and is not part of this change.

### 3.4 Mechanical and wiring

Proposed panel layout (three columns of three lamps, one row per group; the team may reorder, but keep each lamp's
colour as in section 2):

```
   SYSTEM        POWER (white)      HEARTBEAT (green)    FAULT (red)
   COMMS         LORA TRAFFIC (wh)  CLOUD SYNC (green)   SECURITY (red)
   PROCESS       IRRIGATION (green) RAIN LOCK (white)    BUFFER / SD (amber)
                                    [ LAMP TEST button ]
```

The right-hand column carries the alarms (red, red, amber).

* **Hole:** 16 mm for each lamp (per the product page). Drill with a step bit or a hole punch, deburr, and test-fit one
  lamp in a scrap piece of the same panel material first.
* **Pitch:** 35 mm between centres (lamp head plus room for a label under each lamp); panel area at least
  about 120 x 140 mm including the group headings and the button.
* **Depth:** the lamp body length is not given on the product page; measure the first lamp and allow that depth plus
  wiring clearance behind the panel.
* **Terminals:** the page does not say whether the lamp has solder tabs, screw terminals or leads. **TO CONFIRM on
  arrival.** The BOM below covers the soldered case (wire, heat-shrink); change it if the lamps arrive with leads.
* **Polarity:** the lamp is DC with a built-in resistor: positive to the 5 V (fused) side, negative to the MOSFET drain.
  Verify with a bench supply and a current limit on the first lamp.
* **Wiring:** a twisted pair per lamp to the screw-terminal blocks of the driver board; keep lamp wiring away from the
  LoRa antenna cable and the Pico serial cable.
* **Labels:** one label under each lamp, one for the button, and the three group headings (13 labels), in
  waterproof vinyl or printed tape.

### 3.5 Bill of materials (complete)

Quantities include a small number of spares. Only the lamp price was seen on a product page (169 rupees for the
red one); all other prices are left out on purpose until checked at order time.

**A. Indicator lamps and control**

| Qty | Item | Specification | Note |
|---|---|---|---|
| 3 | white 16 mm metal LED indicator lamp | 3-9 V, 15 mA, IP65, 16 mm hole | POWER, LORA TRAFFIC, RAIN LOCK |
| 3 | green 16 mm metal LED indicator lamp | same | HEARTBEAT, CLOUD SYNC, IRRIGATION |
| 1 | amber (yellow) 16 mm metal LED indicator lamp | same | BUFFER / SD |
| 2 | red 16 mm metal LED indicator lamp | same (Robu SKU 1364598, 169 rupees) | FAULT, SECURITY |
| 4 | spare lamps: one each of white, green, amber, red | same | prototype spares and the qualification set |
| 1 | momentary push button, normally open, 16 mm panel mount | metal or sealed, IP65 if available | LAMP TEST |
| 1 | spare push button | same | |

The nine lamps cost about 1,521 rupees at 169 each (price seen for red only); with the four spares about 2,197. Confirm that
each colour's own page shows 3-9 V, 15 mA and a 16 mm hole.

**B. Switching and driver board**

| Qty | Item | Specification | Note |
|---|---|---|---|
| 10 | N-channel MOSFET **IRLML6344TRPBF** (Infineon, SOT-23) | 30 V, Rds(on) 37 mohm max at Vgs 2.5 V, Vgs(th) 0.5-1.1 V, Vgs +-12 V | 8 used, 2 spare; verified on the Infineon datasheet |
| 10 | SOT-23 to DIP breakout adapter boards | 2.54 mm pitch | for hand soldering on perfboard |
| 10 | resistor 100 ohm, 1/4 W | 5% or better | gate series resistors (8 + 2 spare) |
| 10 | resistor 100 kohm, 1/4 W | 5% or better | gate pull-downs (8 + 2 spare) |
| 1 | electrolytic capacitor 100 uF, 16 V | | across the lamp rail near the driver |
| 2 | ceramic capacitor 100 nF | | decoupling |
| 1 | perfboard, double-sided, about 70 x 90 mm | | driver board; add a spare |
| 2 | pin header strips, 2.54 mm, 1 x 40 | | board connections |
| 20 | Dupont jumper wires, female-female | | PCA9685 channel header to the driver board |

An alternative to the IRLML6344TRPBF is the AO3400A (SOT-23, 30 V): check the manufacturer datasheet for its
Rds(on) at 2.5 V before using it; the distributor pages seen did not show that value.

**C. Protection and power**

| Qty | Item | Specification | Note |
|---|---|---|---|
| 1 | fuse holder (panel or inline) for 5 x 20 mm fuses | | lamp branch on the 5 V rail |
| 5 | fuse 5 x 20 mm, 0.5 A, fast-acting | | 1 fitted, spares |
| 1 | 5 V rail (buck converter, at least 3 A) | already specified in `NODE_B_POWER.md` | not a new purchase |

**D. Wiring and connections**

| Qty | Item | Specification | Note |
|---|---|---|---|
| 10 | screw terminal block, 2-way, 5.0 mm pitch | | one per lamp (9) and one for the button |
| 2 | screw terminal block, 3-way, 5.0 mm pitch | | 5 V in, ground, spare |
| 1 | hook-up wire 24 AWG, red, 5 m | stranded | lamp positive |
| 1 | hook-up wire 24 AWG, black, 5 m | stranded | lamp negative |
| 1 | hook-up wire 24 AWG, yellow, 3 m | stranded | gate and signal lines |
| 1 | heat-shrink tubing assortment, 2-6 mm | | terminal insulation |
| 1 | ferrule assortment, 0.25-0.5 mm2 | optional | tidy terminal ends |
| 1 | cable tie and adhesive clip pack | | wire dressing behind the panel |

**E. Labels and panel work**

| Qty | Item | Specification | Note |
|---|---|---|---|
| 1 | waterproof vinyl label sheet or label-printer tape | | 13 labels: 9 lamps, the button, 3 group headings |
| 1 | step drill bit or 16 mm hole punch | covers 16 mm | panel holes |
| 1 | deburring tool or fine file | | edge finishing |

**F. Test equipment (use what the project already has)**

| Item | Use |
|---|---|
| digital multimeter with a mA range | lamp current at 4.75, 5.0 and 5.25 V |
| adjustable bench supply, or the 5 V buck with its meter | qualification of each lamp colour |
| polarity and brightness check on the first lamp of each colour | before drilling the panel |

**G. Already part of Node B (not new purchases)**

PCA9685 breakout, ESP32, the 5 V buck converter and the battery system, and the `AgroSmart_BringUp_NodeB` sketch,
which will step through the lamps.

**Order checklist:** (1) lamps A and the button, (2) MOSFETs and adapter boards, (3) resistors, capacitors, fuse
parts, (4) terminals, wire and labels, (5) the panel tools. Order the lamps first; do the qualification before
buying anything that depends on the lamp's terminal type or depth.

## 4. Firmware

### 4.1 Design

* New pure-logic module `lamp_logic.h/.cpp` replaces the colour rules of `led_logic`: a table of the nine
  conditions in section 2 with their timing (heartbeat blink, traffic pulse, security hold, cloud timeout), a
  lamp-test override and no colours, patterns, PWM levels or polarity.
* New inputs for `LedInputs`, each a small accessor in the task that owns the data:
  `loraLastActivityMs()` (any valid packet received or sent), `cloudLastSuccessMs()` (a successful Supabase POST),
  `decisionRainLockActive()` (latest decision reason), `loraLastSecurityEventMs()` (the existing SRIJAN
  rejection time), the SD and queue-fill fields already in the health snapshot.
* `led_task.cpp` keeps the I2C and PCA9685 handling, writes only full-on or full-off per used channel and
  reads the LAMP TEST button (GPIO 25, internal pull-up, 30 ms debounce).
* **Profile switch:** `INDICATOR_PROFILE` in `config.h`: `PANEL` (default) or `RGB_BENCH` (the current code,
  kept only until the panel is verified). Then the RGB profile and `led_logic.*` are deleted (separate commit).
* `LAMP_TEST_PIN 25` added to `pins.h`, the pin test, the wiring page and the bring-up sketch.

### 4.2 Behaviour rules

* **No automatic boot lamp test.** Lamps show the real state from the first cycle. An all-lamps boot test would
  falsely show FAULT, SECURITY and IRRIGATION. A `LAMP_BOOT_TEST` switch (default 0) is available if the team
  later wants one.
* **No dimming and no PWM:** outputs are on or off.
* Lamp state is recomputed and rewritten every 50 ms, so a transient I2C error clears itself.
* If the LED task cannot reach the PCA9685, the existing health monitor reports it (`PCA9685 not found`) and
  the lamps are dark.

### 4.3 Tests (all on the PC)

1. Each lamp: inputs in, expected on/off out, including every boundary (cloud timeout, security hold, queue 80%).
2. HEARTBEAT blinks only while all tasks are alive; stops when one is stale.
3. LORA TRAFFIC lights for 100 ms after an event and not otherwise.
4. FAULT does not light for a missing SD card; BUFFER / SD does.
5. Output levels are only 0 or full scale; channels are unique and within 0 to 15.
6. Lamp test lights every controlled lamp and changes nothing else.
7. Colour-code consistency: the colour of each lamp matches section 1 (checked from one table in the code).
8. Pin test: GPIO 25 is unique and free; the wiring page lists it.

## 5. Work plan and gates

| Step | What | Who | Gate (done when) |
|---|---|---|---|
| 1 | Team confirms the eight functions (section 2) | team | list agreed |
| 2 | Order the parts of section 3.5; qualify the lamps on arrival (section 3.2) | team | every colour measured at 4.75, 5.0, 5.25 V |
| 3 | `lamp_logic` + tests + new accessors + profile switch + `led_task` changes + pin test | firmware | host tests pass, all variants build |
| 4 | Update bring-up sketch: step through each lamp, read the button | firmware | builds, steps documented |
| 5 | Update wiring page, file map, README | firmware | include check and pin tests pass |
| 6 | Build the driver board on perfboard: one lamp first, then all eight | team | bring-up sketch lights each lamp in turn |
| 7 | Bench acceptance (section 6) | team | checklist signed |
| 8 | Remove the RGB profile and `led_logic` | firmware | clean build, tests pass |

Steps 3 to 5 need no hardware and leave the RGB profile working for Monday.

## 6. Bench acceptance checklist

1. Lamp supply at its minimum and maximum intended voltage (4.75 V and 5.25 V): every lamp lit
   in turn through the bring-up sketch is clearly visible; note each lamp's measured current.
2. Output polarity: PCA9685 channel HIGH lights the lamp, LOW turns it off, for all eight.
3. Power on with the ESP32 unpowered and the lamp supply present: POWER lit, all other lamps dark.
4. Reset the ESP32 during operation: all controlled lamps dark during the reset, normal state afterwards.
5. Healthy system: HEARTBEAT blinks, no red or amber lamp.
6. Freeze the firmware (infinite loop test build): HEARTBEAT stops blinking.
7. Send a LoRa packet: LORA TRAFFIC pulses once.
8. Block Supabase (wrong key or firewall) while WiFi stays up: CLOUD SYNC goes dark after the timeout.
9. Pull the SD card: BUFFER / SD lit, FAULT not lit.
10. Raise the rain lock (rain gauge or test record): RAIN LOCK lit.
11. Pump running as reported by Node C: IRRIGATION lit.
12. Send a frame with a wrong authentication tag (with SRIJAN on): SECURITY lit for the hold time.
13. Hold LAMP TEST: every controlled lamp lit; release: back to the real state; pump and relays unaffected.
14. Short the lamp branch output (fuse test): the 0.5 A fuse opens and the rest of Node B keeps running.
15. Cause an I2C fault (disconnect the PCA9685 clock): the health monitor reports it, lamps go dark, and they
    recover after reconnection without a reboot.

## 7. Open points

* **TO CONFIRM:** the eight lamp functions and their wording (section 2).
* **TO CONFIRM on arrival:** each colour's current and brightness at 4.75-5.25 V; terminal or lead type; lamp body depth;
  that the page for each colour shows 3-9 V, 15 mA and a 16 mm hole.
* `CLOUD_OK_TIMEOUT_MS`, the SECURITY hold time and the queue threshold (defaults in section 2).
* Whether to build the optional expansion (section 2).
* Whether to add a hardware supervisor on the PCA9685 output enable (section 3.3).
