# Node B - industrial panel indicators: plan (revision 3)

Status: **decided** to replace the three RGB LEDs with panel-mount indicator lamps (two candidates compared in section 3.2c: a 6 mm metal lamp and a 30 mm AD16-30DS) with a
fixed functional colour code, powered from Node B's 12.8 V LiFePO4 battery (`NODE_B_POWER.md`).
Revision 3 follows a design review. Items marked **DEFAULT** are proposals the team can still change; items
marked **TO CONFIRM** need a decision or a datasheet value before the design is frozen.

## 0. What changed in revision 3

| Review finding | Resolution |
|---|---|
| Lamp functions must match the eight diagnostic channels in the original brief | The baseline is now those eight functions plus a hardwired POWER lamp (section 2). The extra lamps of revision 2 (node links, pump fault, ...) are an optional expansion. **TO CONFIRM:** the eight functions as written in section 2 are taken from the review; they are not present in this repository |
| A "12-24 V" lamp is not guaranteed to work from 10 V to 14.6 V | The lamps no longer connect to the raw battery. DEFAULT: **a regulated lamp rail matched to the lamp's rating**: 6.0 V from a small buck converter for the candidate 6 V lamp, or the 5 V rail for 5 V lamps (section 3.2) |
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

### 3.2 Lamp supply

| Option | Verdict |
|---|---|
| **For lamp A (6 V, 30 mm): a dedicated 6.0 V lamp rail** | a small adjustable buck converter from the battery (input rating above 14.6 V, output at least 0.5 A), adjusted and checked with a meter to 6.0 V **before any lamp is connected**, with the 0.5 A fuse; nine lamps at about 20 mA are 0.18 A; battery draw about 1.9 times lower than 12 V lamps for the same lamp current |
| **For lamp B (3-9 V, 6 mm): the regulated 5 V rail** | 3-9 V covers 5 V, so no extra converter is needed; a 6.0 V rail would also be inside its range, so one 6.0 V lamp rail can serve both lamps if the panel mixes sizes |
| Regulated 12 V branch | needs a buck-boost converter that covers the full 10-14.6 V battery range, then 12 V lamps; adds a converter, losses and a part to qualify |
| Raw battery rail | only with lamps whose **manufacturer-documented operating range covers the whole usable battery range (10-14.6 V)**. A "12-24 V" label is not enough (the design review cites the 12 V APEM Q8 as rated 10.8-13.2 V; not verified here) |

Selection rule for the lamp part: record the **exact manufacturer part number**, its permissible supply range and
its current at the minimum and maximum of the range it will actually see (about 5.7 to 6.3 V for the 6 V rail,
4.75 to 5.25 V for the 5 V rail).
**TO CONFIRM:** the lamp part (section 3.2a). Do not run a 6 V lamp from the 5 V rail unless a bench test shows
it is bright enough in every colour.

Protection: the lamp branch has its own 0.5 A fuse.

### 3.2a Candidate lamp A: Robu "AD16-30DS" 6 V (product page SKU 1364503 is the blue one)

| Property (from the product page) | Value |
|---|---|
| Rating / operating voltage | 6 V, "AC/DC 6V" (no tolerance stated) |
| Current consumption | "20" (the unit is not shown; taken as mA, **to verify**) |
| Size | 30 mm; mounting hole 28 mm; head diameter 36 mm; length 54 mm |
| Body / protection | plastic, IP65 |
| Colours | the page shows blue, white, red, yellow and green versions |
| Brand / MPN | "Generic" / "N/A" |
| Price | 53 rupees each incl. GST (when viewed) |

Assessment against this plan:

1. **Size:** 30 mm is far larger than the 8-12 mm lamps discussed earlier. Nine lamps need a panel of about
   150 x 150 mm at a 50 mm pitch, plus 54 mm of depth behind it. **TO CONFIRM:** the enclosure allows this; if the
   panel must stay compact, choose 8-12 mm lamps instead.
2. **Voltage:** rated 6 V with no tolerance. Do not feed it from the 5 V rail: lamps marked AC/DC may contain a
   rectifier, and any drop in the lamp leaves an LED of a high-voltage colour (blue, white) very dim at 5 V. Use
   the regulated 6.0 V rail of section 3.2.
3. **No manufacturer part number or datasheet:** the BOM rule "exact manufacturer part number" cannot be met.
   Acceptable for a prototype only after qualification (below); for a production build prefer a branded part with a
   datasheet.
4. **Qualification before the full order:** buy one lamp of each colour needed (white, green, amber/yellow, red)
   and bench-test: current and brightness at 5.7, 6.0 and 6.3 V; temperature after an hour lit; blinking at
   1 Hz and 100 ms pulses (no flicker, no delay from an internal capacitor); whether polarity matters.
5. **Fit with the colour code:** white, green, amber and red are all offered; blue is not needed (reserved).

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

### 3.2b Candidate lamp B: Robu "Red 3-9V 6mm LED Metal Indicator Light with 15CM Cable" (SKU 1364600 is the red one)

| Property (from the product page) | Value |
|---|---|
| Voltage rating | 3 to 9 V (DC; red and black leads, so polarity matters) |
| Rated current | 10 mA |
| Size / mounting hole | 6 mm / 6 mm |
| Body / protection | stainless steel 304, IP65, 2 g |
| Leads | 15 cm cable already attached |
| Colours | the page shows green, amber, white, red and blue versions |
| Brand / MPN | "Generic" / "N/A" |
| Price | 99 rupees each incl. GST (when viewed) |

Assessment:

1. **Voltage:** 3-9 V covers the regulated 5 V rail, so no second converter is needed, and it also covers a 6.0 V rail.
   Unlike lamp A there is a stated range, not a single rating.
2. **Power:** 10 mA per lamp. Nine lamps lit are 0.09 A at 5 V: exactly the lamp allowance already inside the 5 V rail
   budget of `HARDWARE_WIRING.md`.
3. **Brightness is the risk, not current.** The page does not say at what voltage 10 mA applies. With a built-in
   resistor sized for the top of a 3-9 V range, the current at 5 V may be well below 10 mA, and blue or white
   versions (higher LED voltage) will be dimmer than red. A 6 mm lamp is also small. Test every colour at 4.75,
   5.0 and 5.25 V, indoors and in daylight, before ordering the full set.
4. **Mechanical:** a 6 mm hole and the short body make a compact panel (nine lamps fit in about 90 x 90 mm at a
   30 mm pitch, leaving room for a legend under each). The 15 cm leads are short: splice to the driver board on a terminal strip or extend with
   ferrules; keep the polarity (red to the supply, black to the MOSFET drain).
5. **No manufacturer part number or datasheet:** same limitation as lamp A; qualification before the full order.
6. **Colour code fit:** white, green, amber and red are shown; each colour is a separate product page, so confirm
   each is in stock and has the same 3-9 V rating.

### 3.2c Choosing between the two

| Property | Lamp A: AD16-30DS | Lamp B: 6 mm metal |
|---|---|---|
| Supply | 6 V, no tolerance stated: needs a 6.0 V rail (second buck) | 3-9 V: the 5 V rail directly |
| Current | "20" (unit unstated) | 10 mA |
| Panel space for nine lamps | about 150 x 150 mm, 54 mm deep | about 90 x 90 mm, shallow |
| Visual weight ("importance") | high, readable from a distance | low; needs good labels, check daylight visibility |
| Extra hardware | adjustable 6 V buck | none |
| Battery draw (all nine lit) | about 1.2 W | about 0.5 W |

Recommendation: **lamp B on the 5 V rail for the whole panel** unless the team specifically wants large lamps for
visual weight. If both are wanted, a mixed panel is possible with one 6.0 V lamp rail (both lamps work on it): put
lamp A (30 mm) on the two red alarms, FAULT and SECURITY, and lamp B on the rest. Do not mix sizes without a reason:
the colour code already carries the importance.

### 3.2d Lamp B family: the same 3-9 V metal lamp in several sizes (Robu, generic, IP65, prices incl. GST when viewed)

| Size | Price | Rated current | Mounting hole | Note |
|---|---|---|---|---|
| 6 mm | 99 rupees (red, with cable) | 10 mA | 6 mm | smallest, least prominent |
| 8 mm | 88 rupees (green) | not checked | not checked | blue with cable also listed |
| 12 mm | 108 rupees (red, with cable) | 10 mA | 10 mm | page showed "Very Low Stock" |
| **16 mm** | **169 rupees (red, SKU 1364598)** | **15 mA** | confirm on the page's specification tab | blue, green, white, amber and red shown; one 5-star review |
| 22 mm | 205 rupees (white) | not checked | not checked | large |

If **visual clarity** is the priority, the 16 mm lamp is the next step up from 12 mm and still runs on the 5 V rail. Three
ways to buy:

| Panel | Lamps | Approximate cost |
|---|---|---|
| all 12 mm | 9 x 108 | about 970 rupees |
| **mixed: the two red alarms (FAULT, SECURITY) at 16 mm, the rest at 12 mm** | 2 x 169 + 7 x 108 | about 1,095 rupees |
| all 16 mm | 9 x 169 | about 1,520 rupees |

The mixed panel puts visual weight where it matters (the red alarms) and needs no extra hardware, because both
sizes share the 3-9 V range and the 5 V rail. Qualify first: buy one 12 mm and one 16 mm lamp in the same colour and
compare brightness at 5 V indoors and in daylight before ordering the rest.

### 3.4 Mechanical and wiring

* Use **one size for all lamps** unless the team chooses the mixed panel of section 3.2c. Lamp A: cut-out 28 mm,
  54 mm of depth behind the panel. Lamp B: cut-out 6 mm, shallow body, 15 cm leads. For other types the
  cut-out equals the lamp's mounting diameter per its datasheet. Check the
  enclosure wall thickness, the nut thread length and the IP rating before drilling.
* Leave at least one head diameter plus 10 mm between centres (about 46 mm for the 36 mm head of the candidate);
  print each label directly under its lamp, with group headings.
* Brightness must be readable at arm's length in daylight; a larger lamp is brighter than an 8 mm one.
* Driver board inside the enclosure on a terminal strip; twisted pair per lamp; keep lamp wiring away from the
  LoRa antenna cable and the Pico serial cable.

### 3.5 Bill of materials

| Qty | Item | Specification to record |
|---|---|---|
| 1 | white lamp (POWER) | candidate B: Robu 3-9 V 6 mm metal lamp with cable, or candidate A: Robu AD16-30DS 6 V (order each colour's own SKU, qualify first); else exact manufacturer part number, supply range, current |
| 2 | white lamp (LORA TRAFFIC, RAIN LOCK) | same |
| 3 | green lamp (HEARTBEAT, CLOUD SYNC, IRRIGATION) | same |
| 1 | amber lamp (BUFFER / SD) | same |
| 2 | red lamp (FAULT, SECURITY) | same |
| 1 | momentary push button (LAMP TEST) | |
| 8 | N-MOSFET, 100 ohm gate resistor, 100 kohm gate pull-down | Rds(on) at 2.5 V gate, Vds rating (section 3.1) |
| 1 | small adjustable buck converter set to 6.0 V (only for lamp A or a mixed panel) | input rating above 14.6 V, output at least 0.5 A |
| 1 | 0.5 A fuse and holder for the lamp branch | |
| 10 | legend plates (9 lamps and the button) and group headings | |

Lamp current is **measured**, not assumed: record it for the chosen part at the minimum and maximum supply
(`NODE_B_POWER.md`, section 6).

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
| 1 | Team confirms the eight functions, the lamp size, 5 V availability and the exact lamp part | team | list and part numbers agreed |
| 2 | Order lamps, button, MOSFETs, fuse, legends | team | parts ordered |
| 3 | `lamp_logic` + tests + new accessors + profile switch + `led_task` changes + pin test | firmware | host tests pass, all variants build |
| 4 | Update bring-up sketch: step through each lamp, read the button | firmware | builds, steps documented |
| 5 | Update wiring page, file map, README | firmware | include check and pin tests pass |
| 6 | Breadboard the driver stage on one lamp, then all eight | team | bring-up sketch lights each lamp in turn |
| 7 | Bench acceptance (section 6) | team | checklist signed |
| 8 | Remove the RGB profile and `led_logic` | firmware | clean build, tests pass |

Steps 3 to 5 need no hardware and leave the RGB profile working for Monday.

## 6. Bench acceptance checklist

1. Lamp supply at its minimum and maximum intended voltage (5.7 V and 6.3 V for the 6 V rail; 4.75 V and 5.25 V
   for a 5 V rail): every lamp lit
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
* **TO CONFIRM:** the lamp (section 3.2c): lamp B (6 mm, 3-9 V, 5 V rail, recommended) or lamp A (30 mm, 6 V rail,
  150 x 150 mm panel and 54 mm depth), or a mixed panel.
* Lamp size, exact part numbers and measured current.
* `CLOUD_OK_TIMEOUT_MS`, the SECURITY hold time and the queue threshold (defaults in section 2).
* Whether to build the optional expansion (section 2).
* Whether to add a hardware supervisor on the PCA9685 output enable (section 3.3).
