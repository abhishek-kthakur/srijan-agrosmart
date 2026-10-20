# Node B - status indicator panel with audible alarm: proposal for the team decision (revision 5)

Status: **PROPOSAL, vote pending.** Part 1 is the decision brief for the meeting. Part 2 is the complete technical
description (behaviour, hardware wiring, bill of materials, firmware, tests) that the vote would adopt.
Items marked **TO CONFIRM** need a bench check or a datasheet value before the enclosure is drilled.

---

# PART 1 - DECISION BRIEF

## 1.1 What the team is deciding

Node B currently shows its state on **three RGB LEDs** driven by a PCA9685 on a breadboard. The proposal is to replace
them with an industrial-style **status panel**: nine 16 mm metal indicator lamps in standard colours, a buzzer for
the two red alarms, and two buttons (LAMP TEST and SILENCE). This brief compares the options and asks for a vote.

## 1.2 The options

| | **A. Keep the RGB setup** | **B. Panel lamps only** | **C. Panel lamps + buzzer (recommended)** |
|---|---|---|---|
| What it is | 3 RGB LEDs (health, links, pump) | 9 lamps (8 functions + POWER), LAMP TEST button | B plus a buzzer and a SILENCE button |
| Functions shown | 3 lamps, about 9 states, read by colour and pattern | 8 diagnostic functions, one lamp each | same as B, plus an audible alarm for FAULT and SECURITY |
| Readable at a glance | colour mixing, breathing and blink codes need explaining | one meaning per lamp, standard colours (red fault, amber warning, green normal, white monitoring) | same, and an alarm is noticed without looking at the panel |
| Audible alarm | none | none | yes, with a silence button |
| Field suitability | breadboard LEDs, not sealed | IP65 metal lamps (generic, to be bench-qualified) | same, and a buzzer sealed or ported (section 5.8) |
| Extra cost | none (parts in hand) | lamps about 1,521 rupees (2,197 with 4 spares), plus small parts | B plus buttons and a buzzer (about 50 to 500 rupees, by type) |
| Firmware work | none | about 1 day: new lamp logic, data hooks, tests, bring-up sketch | B plus about half a day for the buzzer logic and tests |
| Panel size | a few millimetres | about 120 x 140 mm | about 120 x 175 mm |
| Main risk | not a professional-looking status panel; no alarm sound | generic lamps: brightness at 5 V and the terminal type are unknown until the first lamps arrive | B's risks, plus the buzzer voltage range (12 V part on a 10-14.6 V battery) or enclosure sealing (5 V part) |
| Battery cost | small | about +0.3 W typical (nine lamps lit at most 0.135 A) | same; the buzzer sounds only during an alarm |

Option A is not removed by B or C: the firmware keeps an **RGB profile** next to the panel profile (a configuration switch),
so the breadboard setup keeps working until the panel is built and verified.

## 1.3 What the panel would show (options B and C)

| Group | Lamp (colour) | Lit when |
|---|---|---|
| SYSTEM | POWER (white) | the lamp supply is present |
| SYSTEM | HEARTBEAT (green) | blinks 1 Hz while the firmware runs and the watchdog is satisfied |
| SYSTEM | FAULT (red) | hardware or battery fault |
| COMMS | LORA TRAFFIC (white) | pulses on each radio packet |
| COMMS | CLOUD SYNC (green) | a successful Supabase upload within 25 minutes |
| COMMS | SECURITY (red) | an authenticated frame was rejected in the last 10 minutes |
| PROCESS | IRRIGATION (green) | Node C reports the pump running |
| PROCESS | RAIN LOCK (white) | the latest decision was blocked by the rain lock |
| PROCESS | BUFFER / SD (amber) | SD missing or full, or the upload queue 80% full |

Option C adds: **buzzer** (sounds for FAULT and SECURITY only), **SILENCE** button, **LAMP TEST** button.

## 1.4 Recommendation

Adopt **option C**, built as an enclosure revision and **not** before Monday's bench work:

1. The eight functions give every diagnostic channel its own lamp, which is easier to read, to document and to test.
2. The buzzer makes the two red alarms noticeable from across a room, which a lamp alone cannot do.
3. The RGB profile stays in the firmware until the panel passes its bench checks, so nothing is lost if a lamp
   or the buzzer fails qualification.
4. Qualify a small sample first (one lamp of each colour and one buzzer), then order the rest.

## 1.5 Vote sheet

| # | Question | Options | Result |
|---|---|---|---|
| 1 | Adopt the panel? | A keep RGB / B lamps only / **C lamps + buzzer** | |
| 2 | Lamp functions | the eight of section 3 / eight plus the optional expansion lamps | |
| 3 | Buzzer type (if C) | B1 internal 5 V buzzer / **B2 16 mm panel-mount 12 V buzzer** (after voltage qualification) | |
| 4 | Panel size | about 120 x 175 mm as drawn in section 5.9 / team's alternative | |
| 5 | Schedule | build after Monday's bench work / start now | |
| 6 | If not adopted | stay on RGB for the product / revisit after the first field trial | |

## 1.6 Presentation outline (about 10 minutes)

1. Problem: the current RGB LEDs and what they cannot show (slide with section 1.2, row "Functions shown").
2. Proposal: the three options (table 1.2).
3. The panel: layout and colour code (sections 3 and 5.9).
4. The audible alarm and silence behaviour (section 4).
5. How it is wired: block diagram and terminal map (sections 5.1 to 5.4).
6. Cost, effort, risk (table 1.2 and section 6).
7. Plan, gates and what could go wrong (sections 9 and 11).
8. Vote (section 1.5).

## 1.7 After the vote

* **A:** nothing changes; the RGB bring-up and tests already exist.
* **B or C:** the team orders the sample (section 6), the firmware follows section 7, and the work plan of section 9 runs
  with a gate after each step.

---

# PART 2 - TECHNICAL DESCRIPTION

## 2. Colour code

One colour always means one kind of condition (IEC 60204-1 / IEC 60073 meanings; secondary sources: PLCtalk and
Industrial Monitor Direct; check the published standard before quoting exact wording).

| Colour | Meaning on this panel | Lamps |
|---|---|---|
| **Red** | fault or alert: act now | FAULT, SECURITY |
| **Amber** | warning, abnormal but not yet a fault | BUFFER / SD |
| **Green** | normal, healthy, running | HEARTBEAT, CLOUD SYNC, IRRIGATION |
| **White** | confirmation or monitoring: a function is present or active | POWER, LORA TRAFFIC, RAIN LOCK |
| **Blue** | an operator action is required (a reset) | none today, reserved |

Rules: (1) steady lamps show a state; only HEARTBEAT (blink) and LORA TRAFFIC (pulse) show events; (2) one colour per
lamp, always; (3) a new lamp takes the colour of its meaning; (4) nothing on the panel claims a safety function: it is
not an emergency-stop circuit, and the buzzer is an operator alert, not a certified alarm.

## 3. Lamp set (8 controlled lamps + 1 hardwired)

| # | Reference | Label | Colour | PCA9685 channel | Lit when |
|---|---|---|---|---|---|
| 1 | LP1 | POWER | white | none (hardwired) | the lamp supply is present |
| 2 | LP2 | HEARTBEAT | green | 0 | blinks at 1 Hz (500 ms on / 500 ms off) while the LED task runs **and** the health monitor reports every task alive; stays off or frozen otherwise |
| 3 | LP3 | LORA TRAFFIC | white | 1 | pulses for 100 ms on each valid packet received or sent |
| 4 | LP4 | CLOUD SYNC | green | 2 | the last successful Supabase communication is newer than `CLOUD_OK_TIMEOUT_MS` (DEFAULT 25 minutes: two node-health periods of 10 minutes plus margin) |
| 5 | LP5 | IRRIGATION | green | 3 | Node C reports the pump running (and Node C was heard recently) |
| 6 | LP6 | RAIN LOCK | white | 4 | the latest irrigation decision was blocked by the rain lock |
| 7 | LP7 | BUFFER / SD | amber | 5 | the SD card is missing or critically full, or the cloud upload queue is at least 80% full |
| 8 | LP8 | FAULT | red | 6 | a hardware or battery fault: an I2C bus or sensor fault, LoRa radio offline, heap critical, a stale task, Node C actuator fault, or Node C battery gate closed |
| 9 | LP9 | SECURITY | red | 7 | an authenticated-link frame was rejected (bad authentication or replay) within the last 10 minutes; needs `SRIJAN_ENABLED 1`, otherwise it can never light |

The SD fault is shown only by BUFFER / SD, not by FAULT, so each condition is identifiable on its own lamp.

What the lamps prove, so the panel does not overstate:

* **HEARTBEAT**: firmware is executing and the watchdog is satisfied; a frozen ESP32 stops the blinking.
* **IRRIGATION**: the pump state *reported by Node C* (Node B has no pump sensor of its own).
* **CLOUD SYNC**: end-to-end communication with Supabase, not just a WiFi association.
* **SECURITY**: a heuristic; rejected frames can also come from a mis-keyed node; the log has the detail.

Optional expansion (only if voted in, vote item 2): SYSTEM OK (green), NODE A LINK (green), NODE C LINK (green),
STOP ACTIVE (amber, a software inhibit of automatic irrigation, **not** a safety stop). Each needs one more driver
channel (the PCA9685 has 16; channels 0 to 8 are used).

## 4. Buzzer behaviour (option C)

| Situation | Sound |
|---|---|
| SECURITY alarm active | three short beeps (100 ms on / 100 ms off), then a 1.4 s pause, repeating (2 s cycle) |
| FAULT alarm active | steady beeping at 1 Hz (500 ms on / 500 ms off) |
| both active | the SECURITY pattern (higher priority) |
| SILENCE button pressed | the buzzer stops; it stays silent until the alarm clears or the other alarm class becomes active |
| alarm still active after `BUZZER_RESOUND_MS` (DEFAULT 30 minutes) | sounds again, so a silenced fault is not forgotten |
| SILENCE and LAMP TEST held together for 1 s | one 200 ms beep (buzzer test) |
| anything else (warnings, normal operation, boot) | silent |

The lamps stay lit while an alarm is silenced; SILENCE affects only the sound. The buzzer is enabled by
`BUZZER_ENABLE` (DEFAULT 1) so it can be switched off for a bench without a buzzer fitted.

## 5. Hardware

### 5.1 Block diagram

```
   12.8 V LiFePO4 battery
        |
   [2 A main fuse]-[isolator switch]-[TVS]---+------------------[F2 0.5 A]------------------+
                                             |                                              |
                                  [buck 12.8 V -> 5 V, >= 3 A]                      (option B2 only)
                                             |                                              |
                          +------- 5 V rail -+----> ESP32 VIN, SD module, Pico VSYS         |
                          |                                                                  |
                       [F1 0.5 A]                                                            |
                          |                                                                  |
                    +5V_LAMP rail ---+----> LP1 POWER lamp (+) ... (-) GND   (hardwired)    |
                                     |                                                       |
                                     +----> LP2..LP9 lamps (+)                              |
                                                                                             |
   ESP32 3V3 -> PCA9685 VCC          LP2..LP9 lamps (-) --- drain Q1..Q8                    |
   ESP32 GPIO33 -> PCA9685 SDA       BZ1 buzzer (-) ------- drain Q9  <----- BZ1 (+) -------+  (B2) or +5V_LAMP (B1)
   ESP32 GPIO32 -> PCA9685 SCL
   PCA9685 OE# -> GND                gates Q1..Q9 <-[100 ohm]- PCA9685 channel 0..8 ; each gate -[100 kohm]- GND
   PCA9685 ch 0..8 -> Q1..Q9         sources Q1..Q9 -> GND (star point)

   ESP32 GPIO25 --- SW1 LAMP TEST --- GND                 (internal pull-up)
   ESP32 GPIO39 --- SW2 SILENCE   --- GND  + 10 kohm to 3V3 + 100 nF to GND   (GPIO39 has no internal pull-up)
```

### 5.2 Reference designators

| Ref | Part | Ref | Part |
|---|---|---|---|
| LP1 to LP9 | the nine 16 mm lamps (section 3) | R1 to R9 | 100 ohm gate series resistors |
| BZ1 | buzzer (section 5.8) | R11 to R19 | 100 kohm gate pull-down resistors |
| Q1 to Q8 | MOSFETs for LP2 to LP9 | R21 | 10 kohm pull-up (SW2) |
| Q9 | MOSFET for BZ1 | C1 | 100 uF 16 V across +5V_LAMP |
| SW1 | LAMP TEST push button | C2, C3, C4 | 100 nF: rail decoupling, SW2 debounce, SW1 debounce |
| SW2 | SILENCE push button | D1 | 1N5819 or 1N4007 diode across BZ1 (flyback) |
| F1 | 0.5 A fuse, lamp branch (5 V) | F2 | 0.5 A fuse, buzzer branch (battery rail, option B2) |

### 5.3 Terminal block map (driver board)

| Block | Positions | Connects |
|---|---|---|
| TB1 (3-way) | 1: +5V_LAMP (after F1), 2: GND, 3: spare | supply in from the 5 V rail |
| TB2 (2-way) | + / GND | LP1 POWER (no MOSFET: always on) |
| TB3 to TB10 (2-way) | + (+5V_LAMP) / - (to drain Q1..Q8) | LP2 to LP9, in the order of the table in section 5.4 |
| TB11 (2-way) | + (supply) / - (to drain Q9) | BZ1 |
| TB12 (2-way) | GPIO25 / GND | SW1 LAMP TEST |
| TB13 (2-way) | GPIO39 / GND | SW2 SILENCE |
| TB14 (3-way) | 1: +BATT_FUSED (after F2), 2: GND, 3: spare | buzzer supply, option B2 only |

### 5.4 Netlist (from, to, wire)

Wire: 24 AWG stranded. Colours: lamp positive red, lamp negative black, gate and signal yellow, button leads white,
battery feed red.

| Net | From | To | Note |
|---|---|---|---|
| +5V_LAMP | buck 5 V output, through F1 | TB1-1, then TB2+, TB3+ to TB10+ (and TB11+ for option B1) | one fused branch |
| GND (star) | battery negative, buck GND, ESP32 GND, PCA9685 GND, TB1-2, driver-board GND bus | all MOSFET sources, TB2-, TB12-, TB13-, TB14-2 | single star point |
| I2C-1 | ESP32 GPIO33 (SDA), GPIO32 (SCL), 3V3, GND | PCA9685 SDA, SCL, VCC, GND | existing connections |
| OE# | PCA9685 OE# | GND | outputs always enabled |
| CH0 | PCA9685 channel 0 PWM pin | R1 to gate Q1; drain Q1 to TB3- | LP2 HEARTBEAT |
| CH1 | channel 1 | R2, Q2, TB4- | LP3 LORA TRAFFIC |
| CH2 | channel 2 | R3, Q3, TB5- | LP4 CLOUD SYNC |
| CH3 | channel 3 | R4, Q4, TB6- | LP5 IRRIGATION |
| CH4 | channel 4 | R5, Q5, TB7- | LP6 RAIN LOCK |
| CH5 | channel 5 | R6, Q6, TB8- | LP7 BUFFER / SD |
| CH6 | channel 6 | R7, Q7, TB9- | LP8 FAULT |
| CH7 | channel 7 | R8, Q8, TB10- | LP9 SECURITY |
| CH8 | channel 8 | R9, Q9, TB11- | BZ1 |
| gate pull-downs | each gate | R11 to R19 to GND | lamps and buzzer off while the ESP32 boots or is unpowered |
| flyback | TB11+ | D1 cathode; D1 anode to TB11- | across the buzzer |
| BUZZER+ (B2) | battery positive after the main fuse, isolator and TVS, through F2 | TB14-1 then TB11+ | 12 V buzzer only |
| BUTTON1 | ESP32 GPIO25 | TB12-1; TB12-2 to GND; C4 across them | LAMP TEST |
| BUTTON2 | ESP32 GPIO39 | TB13-1; TB13-2 to GND; R21 from GPIO39 to 3V3; C3 across TB13 | SILENCE |

PCA9685 breakout note: each channel has a 3-pin header (ground, V+, PWM). Use only the **PWM** pin of channels 0 to 8
(with a female jumper to the driver board); leave V+ unused.

### 5.5 One driver channel (the same for every lamp and for the buzzer)

```
 +5V_LAMP (fused) ---- lamp (+)          lamp has a built-in series resistor
 lamp (-) -------------- drain  Q  (IRLML6344TRPBF, N-channel)
 PCA9685 channel ----[100 ohm]---- gate
                      gate --[100 kohm]-- GND
 source ------------------------------------ GND (star)
```

MOSFET: IRLML6344TRPBF (Infineon, SOT-23): 30 V, on-resistance 37 mohm max at 2.5 V gate drive, gate threshold
0.5 to 1.1 V, gate rating plus or minus 12 V. The PCA9685 outputs 3.3 V, so the gate is fully driven. A Darlington array is not
used: it drops roughly 0.7 to 1 V, a fifth of a 5 V lamp's supply. ULN2003A has only 7 channels and ULN2803A has 8; the
panel needs 9 switches.

### 5.6 PCA9685 configuration and reset behaviour

* Output mode **totem-pole** (set by the firmware at start-up), so a channel drives the gate high or low.
* Polarity: channel HIGH = lamp or buzzer on.
* OE# tied low (check that the breakout does this).
* On power-up or reset all outputs are off (datasheet default; confirmed by bench steps 3 and 4); the 100 kohm gate
  pull-downs keep the MOSFETs off while the ESP32 boots, while its 3.3 V is absent, and if the PCA9685 is unpowered.
* If the ESP32 freezes the PCA9685 keeps its last output, so lamps and buzzer hold their state; HEARTBEAT blinks from
  software so that its stopping is visible. A hardware supervisor on OE# is possible later.

### 5.7 Buttons

* **SW1 LAMP TEST** on GPIO25 (output-capable, internal pull-up): press to ground; the firmware debounces for 30 ms.
* **SW2 SILENCE** on GPIO39: this pin is **input-only and has no internal pull-up**, so R21 (10 kohm to 3.3 V) is required;
  C3 (100 nF) debounces.
* Both are normally-open, momentary, 16 mm panel types. Keep the leads short or twisted.

### 5.8 Buzzer: the two options (vote item 3)

| | **B1: 5 V active buzzer inside the enclosure** | **B2: 16 mm panel-mount 12 V buzzer** |
|---|---|---|
| Example | 12 mm class, 5 V (3-7 V), up to 30 mA, about 80-85 dB at 10 cm, 2.0-2.7 kHz (several sellers; Robu lists a 5 V active electromagnetic type at 52 rupees, pack size not clear from the page, out of stock when seen) | ProMax 16 mm panel-mount metal buzzer, continuous version (Probots, 422.88 rupees plus GST when seen), IP65, stainless body, screw terminals, 12 V DC |
| Supply | +5V_LAMP rail (TB11+) | battery rail through F2 (TB14), because 5 V is not available in this model |
| Mounting | on the panel's inner side behind a sound port; a sealed enclosure needs an IP-rated acoustic vent | in a 16 mm panel hole, like the lamps; sealed |
| Cost | tens of rupees | about 500 rupees |
| Risk | sound level through the port; sealing; electromagnetic types need D1 | the page states 12 V only: **TO CONFIRM** that it works from 10 V to 14.6 V (battery range); if not, use B1 or a regulated 12 V branch |
| Datasheet | none (generic) | none (generic); qualification on the bench |

Use the **continuous-tone** version of any buzzer (not the self-beeping "intermittent" one), because the firmware makes
the beep patterns. D1 is fitted for both options (an electromagnetic buzzer is a coil).

### 5.9 Panel layout and mechanical

```
      SYSTEM         POWER (white)        HEARTBEAT (green)    FAULT (red)
      COMMS          LORA TRAFFIC (white) CLOUD SYNC (green)   SECURITY (red)
      PROCESS        IRRIGATION (green)   RAIN LOCK (white)    BUFFER / SD (amber)
      CONTROLS       [ LAMP TEST ]        [ SILENCE ]          ( BUZZER )
```

* Hole 16 mm for every lamp, button and the B2 buzzer (the lamp page gives a 16 mm mounting hole): a step bit or a hole
  punch, deburred; test-fit one part in a scrap piece of the same panel material.
* 35 mm pitch between centres; panel area about 120 x 175 mm including the group headings; the right-hand column
  carries the alarms.
* Depth behind the panel: the lamp body length is not given; measure the first lamp (**TO CONFIRM**) and add wiring clearance.
* Terminals: the lamp page does not say whether the lamps have solder tabs, screw terminals or leads (**TO CONFIRM**);
  the BOM covers the soldered case.
* Polarity: lamps and buzzer are DC; positive to the fused supply, negative to the MOSFET drain.
* 16 labels: nine lamps, two buttons, the buzzer, four group headings, in waterproof vinyl or printed tape.

### 5.10 Assembly order

1. Qualify the sample: each lamp colour at 4.75, 5.0 and 5.25 V (current, brightness, polarity, terminal type, body depth).
2. Qualify the buzzer: B1 at 4.75 to 5.25 V; B2 at 10 V and 14.6 V on a bench supply (current, level, no overheating).
3. Build the driver board on perfboard, one channel first (Q1, R1, R11, TB3): test with 3.3 V on the gate input.
4. Add the other channels, the supply terminals, F1, C1, C2 and the star ground.
5. Add Q9, D1, TB11 (and F2, TB14 for B2) and the two button blocks.
6. Connect the PCA9685 PWM pins and the I2C and supply wiring; run the bring-up lamp sequence (section 7).
7. Only then drill the panel and mount lamps, buttons and the buzzer.

### 5.11 Grounding, EMC and protection

* One star ground at the driver board; no ground loops through the panel metal.
* Lamp and buzzer wires away from the LoRa antenna cable and the Pico serial cable.
* F1 protects the 5 V rail from a shorted lamp; F2 protects the battery branch of the buzzer.
* Everything on the panel is low current (lamps 0.135 A at most, buzzer about 30 mA): no heat issues expected.

## 6. Bill of materials (complete)

Quantities include spares. Only the lamp price was seen on a product page (169 rupees, red); the Probots buzzer price
is from its listing; all other prices are left out until checked at order time.

**A. Lamps, buttons and buzzer**

| Qty | Item | Specification | Note |
|---|---|---|---|
| 3 | white 16 mm metal LED indicator lamp | 3-9 V, 15 mA, IP65, 16 mm hole | LP1 POWER, LP3 LORA TRAFFIC, LP6 RAIN LOCK |
| 3 | green 16 mm lamp | same | LP2 HEARTBEAT, LP4 CLOUD SYNC, LP5 IRRIGATION |
| 1 | amber (yellow) 16 mm lamp | same | LP7 BUFFER / SD |
| 2 | red 16 mm lamp (Robu SKU 1364598) | same | LP8 FAULT, LP9 SECURITY |
| 4 | spare lamps: one each of white, green, amber, red | same | spares and qualification |
| 2 | momentary push button, normally open, 16 mm | metal or sealed, IP65 if available | SW1, SW2 |
| 2 | spare push buttons | same | |
| 1 | buzzer (option B1 or B2, section 5.8) | continuous tone | BZ1 |
| 1 | spare buzzer | same | |

Nine lamps are about 1,521 rupees (2,197 with the four spares), at the price seen for red.

**B. Switching and driver board**

| Qty | Item | Specification | Note |
|---|---|---|---|
| 11 | N-channel MOSFET IRLML6344TRPBF (SOT-23) | 30 V, 37 mohm max at 2.5 V gate | 9 used, 2 spare |
| 11 | SOT-23 to DIP breakout adapters | 2.54 mm pitch | hand soldering |
| 11 | resistor 100 ohm 1/4 W | | R1 to R9 and spares |
| 11 | resistor 100 kohm 1/4 W | | R11 to R19 and spares |
| 2 | resistor 10 kohm 1/4 W | | R21 and a spare |
| 1 | electrolytic capacitor 100 uF 16 V | | C1 |
| 4 | ceramic capacitor 100 nF | | C2, C3, C4 and a spare |
| 2 | diode 1N5819 or 1N4007 | | D1 and a spare |
| 2 | perfboard, double-sided, about 70 x 90 mm | | driver board and a spare |
| 2 | pin header strips 2.54 mm, 1 x 40 | | |
| 20 | Dupont jumper wires, female-female | | PCA9685 channel PWM pins to the driver board |

An alternative MOSFET is the AO3400A; check its manufacturer datasheet for on-resistance at 2.5 V first.

**C. Protection and power**

| Qty | Item | Specification | Note |
|---|---|---|---|
| 2 | fuse holder for 5 x 20 mm fuses | | F1 (5 V), F2 (battery, option B2) |
| 10 | fuse 5 x 20 mm, 0.5 A, fast-acting | | fitted and spares |
| - | 5 V buck converter | already in `NODE_B_POWER.md` | not a new purchase |

**D. Wiring and connections**

| Qty | Item | Note |
|---|---|---|
| 12 | screw terminal block, 2-way, 5.0 mm | TB2 to TB13 |
| 2 | screw terminal block, 3-way, 5.0 mm | TB1, TB14 |
| 5 m each | hook-up wire 24 AWG stranded: red, black | lamp and buzzer pairs, supply |
| 3 m each | hook-up wire 24 AWG stranded: yellow, white | gates and signals; button leads |
| 1 | heat-shrink assortment 2 to 6 mm | |
| 1 | ferrule assortment 0.25 to 0.5 mm2 (optional) | |
| 1 | cable ties and adhesive clips | |

**E. Labels and panel work**

| Qty | Item |
|---|---|
| 1 | waterproof vinyl label sheet or printer tape (16 labels) |
| 1 | step drill bit or 16 mm hole punch, deburring tool or file |
| 1 (B1 only) | IP-rated acoustic vent or a drilled sound port with mesh, if the enclosure is sealed |

**F. Test equipment (use what the project has):** a multimeter with a mA range; a bench supply that can give 4.75 to
5.25 V and, for option B2, 10 V to 14.6 V.

**G. Already part of Node B:** PCA9685 breakout, ESP32, the 5 V buck converter and the battery system, the
`AgroSmart_BringUp_NodeB` sketch.

## 7. Firmware

* New pure-logic module `lamp_logic.h/.cpp` replaces the colour rules of `led_logic`: the nine conditions of section 3
  with their timing (heartbeat blink, traffic pulse, security hold, cloud timeout), the lamp-test override, no colours
  or PWM levels or polarity.
* New pure-logic module `buzzer_logic.h/.cpp`: the patterns, priority, silence and re-sound rules of section 4.
* New inputs, each a small accessor in the task that owns the data: `loraLastActivityMs()`, `cloudLastSuccessMs()`,
  `decisionRainLockActive()`, `loraLastSecurityEventMs()` (the existing SRIJAN rejection time), the SD and queue-fill fields
  already in the health snapshot.
* `led_task.cpp` keeps the I2C and PCA9685 handling, writes only full-on or full-off for channels 0 to 8, and reads the two
  buttons (30 ms debounce).
* **Profile switch:** `INDICATOR_PROFILE` in `config.h`: `PANEL` or `RGB_BENCH` (the current code, kept until the panel is
  verified, then removed in a separate commit).
* New settings: `BUZZER_ENABLE` (1), `BUZZER_RESOUND_MS` (1,800,000), `CLOUD_OK_TIMEOUT_MS` (1,500,000),
  `SECURITY_HOLD_MS` (600,000), `LAMP_TRAFFIC_PULSE_MS` (100).
* Pins: `LAMP_TEST_PIN 25`, `SILENCE_PIN 39` in `pins.h`, the pin test, the wiring page and the bring-up sketch
  (the wiring page's table is updated when the pins are added).
* **No automatic boot lamp test and no dimming:** lamps show the real state from the first cycle; outputs are on or off.
  A `LAMP_BOOT_TEST` switch (default 0) can be added if the team wants one.
* The state is recomputed and rewritten every 50 ms, so a transient I2C error clears itself; if the PCA9685 cannot be reached,
  the existing health monitor reports it and the lamps and buzzer are off.

### 7.1 Tests (all on the PC)

1. Each lamp: inputs in, expected on/off out, including every boundary (cloud timeout, security hold, queue 80%).
2. HEARTBEAT blinks only while all tasks are alive; stops when one is stale.
3. LORA TRAFFIC lights for 100 ms after an event and not otherwise.
4. FAULT does not light for a missing SD card; BUFFER / SD does.
5. Output levels are only 0 or full scale; channels are unique and within 0 to 15.
6. Lamp test lights every controlled lamp and changes nothing else.
7. Colour-code consistency: each lamp's colour matches section 2 (checked from one table in the code).
8. Buzzer: each pattern's on/off timing; SECURITY beats FAULT; SILENCE mutes until the alarm clears or the other class
   begins; re-sound after the delay; the buzzer test; silence when `BUZZER_ENABLE` is 0.
9. Pin test: GPIO25 and GPIO39 are unique and free; the wiring page lists them.

## 8. Risks and how each is handled

| Risk | Handling |
|---|---|
| lamp brightness at 5 V unknown | qualification step before drilling (section 5.10) |
| lamp terminals or depth unknown | check on arrival; the BOM covers soldering |
| B2 buzzer voltage range | bench test at 10 V and 14.6 V; fall back to B1 |
| B1 sound through a sealed enclosure | acoustic vent or sound port; measure the level |
| generic parts, no datasheets | qualification measurements are recorded as the datasheet; a branded lamp (for example APEM Q8, 12 V, with a datasheet) is the production alternative |
| a frozen ESP32 leaves lamps in their last state | HEARTBEAT stops blinking; POWER lamp is independent of firmware |
| the buzzer annoys during bench work | `BUZZER_ENABLE` and the SILENCE button |
| team votes for A | the RGB profile and its tests stay; nothing is lost |

## 9. Work plan and gates

| Step | What | Who | Gate (done when) |
|---|---|---|---|
| 1 | Team vote (section 1.5); confirm the eight functions | team | result recorded |
| 2 | Order the sample (one lamp of each colour, buzzer, MOSFETs, small parts); qualify | team | measurements recorded (section 5.10, steps 1 to 2) |
| 3 | Order the rest of section 6 | team | parts ordered |
| 4 | `lamp_logic` and `buzzer_logic` + tests + accessors + profile switch + `led_task` + pin test | firmware | host tests pass, all variants build |
| 5 | Update the bring-up sketch: step through each lamp, the buzzer and the buttons | firmware | builds, steps documented |
| 6 | Update the wiring page, file map and README | firmware | include check and pin tests pass |
| 7 | Build the driver board (section 5.10, steps 3 to 6) | team | bring-up sequence lights each lamp and sounds the buzzer |
| 8 | Bench acceptance (section 10) | team | checklist signed |
| 9 | Drill the panel, mount, final wiring | team | panel acceptance repeated in the enclosure |
| 10 | Remove the RGB profile and `led_logic` | firmware | clean build, tests pass |

Steps 4 to 6 need no hardware and leave the RGB profile working for Monday.

## 10. Bench acceptance checklist

1. Lamp supply at 4.75 V and 5.25 V: every lamp lit in turn through the bring-up sketch is clearly visible; record each
   lamp's current.
2. Output polarity: PCA9685 channel HIGH lights the lamp or sounds the buzzer, LOW turns it off, for channels 0 to 8.
3. Power on with the ESP32 unpowered and the lamp supply present: POWER lit, everything else off.
4. Reset the ESP32 during operation: all controlled outputs off during the reset, normal state afterwards.
5. Healthy system: HEARTBEAT blinks, no red or amber lamp, buzzer silent.
6. Freeze the firmware (infinite loop test build): HEARTBEAT stops blinking.
7. Send a LoRa packet: LORA TRAFFIC pulses once.
8. Block Supabase (wrong key or firewall) while WiFi stays up: CLOUD SYNC goes dark after the timeout.
9. Pull the SD card: BUFFER / SD lit, FAULT not lit, buzzer silent.
10. Raise the rain lock: RAIN LOCK lit.
11. Pump running as reported by Node C: IRRIGATION lit.
12. Send a frame with a wrong authentication tag (SRIJAN on): SECURITY lit for the hold time and the SECURITY beep pattern
    sounds.
13. Cause a FAULT (disconnect the BMP280): FAULT lit and the 1 Hz beeping sounds; press SILENCE: silent, lamp still lit.
14. Keep the fault past `BUZZER_RESOUND_MS` (set to a short test value): the buzzer sounds again.
15. Hold LAMP TEST: every controlled lamp lit; release: back to the real state; pump and relays unaffected.
16. Hold SILENCE and LAMP TEST for 1 s: one 200 ms beep.
17. Option B2: buzzer works at 10 V and at 14.6 V on the bench supply, with no overheating after 10 minutes.
18. Short the lamp branch output (fuse test): F1 opens and the rest of Node B keeps running.
19. Cause an I2C fault (disconnect the PCA9685 clock): the health monitor reports it, lamps and buzzer go off, and they
    recover after reconnection without a reboot.

## 11. Open points

* **TO CONFIRM:** the team's vote (section 1.5) and the eight lamp functions and wording (section 3).
* **TO CONFIRM on arrival:** each colour's current and brightness at 4.75 to 5.25 V; terminal type; body depth; that each colour's page
  shows 3-9 V, 15 mA and a 16 mm hole.
* **TO CONFIRM:** the buzzer type; for B2 its operating range against 10 to 14.6 V.
* `CLOUD_OK_TIMEOUT_MS`, `SECURITY_HOLD_MS`, `BUZZER_RESOUND_MS` and the queue threshold (defaults in sections 3, 4, 7).
* Whether to build the optional expansion lamps (section 3).
* Whether to add a hardware supervisor on the PCA9685 output enable (section 5.6).

## 12. Revision history

| Revision | Change |
|---|---|
| 1 to 2 | first plan; colour code and lamp set |
| 3 | design review: the eight diagnostic functions as the baseline, 5 V rail instead of the raw battery, MOSFET specification, no boot test, no dimming, cloud and stop semantics |
| 4 | lamp decided: nine 16 mm, 3-9 V, 15 mA; complete bill of materials; dropped options (30 mm 6 V lamp, 6/8/12 mm sizes, 10-24 V lamps, mixed sizes) |
| 5 | this document: buzzer and SILENCE button added; decision brief and vote sheet; complete wiring description (netlist, terminal map, assembly order); risks |
