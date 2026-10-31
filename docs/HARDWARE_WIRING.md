# Node B - hardware wiring (ESP32-WROOM-32)

Single source of truth for how Node B is wired. `pins.h` is the code side of this
page; `tests/test_pin_map.py` fails if the two disagree. Older notes in this
folder may show earlier pin choices (SD CS on 15, rain gauge on a UART, ...): this page wins.

## 1. Final pin map

| ESP32 GPIO | Signal | Module pin | Why this pin |
|---|---|---|---|
| **18** | LoRa SCK | SX1278 SCK | VSPI native pin |
| **19** | LoRa MISO | SX1278 MISO | VSPI native pin |
| **23** | LoRa MOSI | SX1278 MOSI | VSPI native pin |
| **5** | LoRa NSS | SX1278 NSS | VSPI native CS (idles high) |
| **4** | LoRa RST | SX1278 RST | plain output, not a boot pin |
| **35** | LoRa DIO0 | SX1278 DIO0 | input-only pin: perfect for a one-way signal, not a boot pin |
| **14** | SD SCK | SD module SCK | HSPI native clock |
| **13** | SD MOSI | SD module MOSI | HSPI native pin |
| **26** | SD MISO | SD module MISO | **not 12**: GPIO 12 selects the flash voltage at boot |
| **27** | SD CS | SD module CS | plain output |
| **21** | I2C-0 SDA | BMP280, DS3231 SDA | default I2C pin |
| **22** | I2C-0 SCL | BMP280, DS3231 SCL | default I2C pin |
| **33** | I2C-1 SDA | PCA9685 SDA, rain gauge SDA | not a boot pin |
| **32** | I2C-1 SCL | PCA9685 SCL, rain gauge SCL | not a boot pin |
| **17** (TX2) | Pico link | Pico **GP9** (UART1 RX, pin 12) | UART2 default pins |
| **16** (RX2) | Pico link | Pico **GP8** (UART1 TX, pin 11) | UART2 default pins |

Spare and safe for future use: **GPIO 25, 36, 39** (36 and 39 are input-only). Planned for the status panel
(`NODE_B_INDICATORS_PLAN.md`, not yet in `pins.h`): GPIO 25 = LAMP TEST button, GPIO 39 = SILENCE button (input-only,
needs an external pull-up).
Never used: **0, 2, 12, 15** (boot-strapping), **6-11** (flash), **1, 3** (USB serial).
16 GPIOs are used in total; the LEDs need none of them (they hang off the PCA9685).

The two I2C buses are deliberately separate. The rain gauge cable runs outdoors and is the
most likely thing to glitch a bus; on I2C-1 it can not freeze the RTC and pressure sensor.

## 2. I2C devices (what a scan must show)

| Bus | Address | Device |
|---|---|---|
| I2C-0 (21/22) | 0x68 | DS3231 RTC |
| I2C-0 | 0x57 | AT24C32 EEPROM on the DS3231 board (optional, ignored by the firmware) |
| I2C-0 | 0x76 (or 0x77) | BMP280 - 0x76 when SDO is tied to GND, 0x77 when tied to 3.3 V. The firmware looks at 0x76 |
| I2C-1 (33/32) | 0x40 | PCA9685 (all address jumpers open) |
| I2C-1 | 0x70 | PCA9685 all-call address (normal, ignore) |
| I2C-1 | 0x1D | SEN0575 rain gauge, **only if its slide switch is on I2C** |

## 3. Power plan

Three rails, one common ground.

| Rail | Source | Feeds |
|---|---|---|
| **5 V** | buck converter from the 12.8 V LiFePO4 battery, 3 A or more (`NODE_B_POWER.md`); on the bench a 5 V / 2 A supply | ESP32 **VIN**, SD module VCC, Pi Pico **VSYS** |
| **3.3 V** | the ESP32 board's 3V3 pin | LoRa VCC, BMP280 VCC, DS3231 VCC, PCA9685 **VCC**, rain gauge VCC |
| **GND** | one common ground | everything, including the Pico |

Do **not** power the DS3231 or the PCA9685 logic (VCC) from 5 V. Their breakout boards
normally have pull-up resistors tied to their own VCC, which would pull the I2C lines to 5 V:
out of specification for the ESP32's pins and enough to damage the BMP280 (3.6 V maximum).
Both chips run happily from 3.3 V. Only PCA9685 **V+** (the LED supply, separate pin) is 5 V.

The nine 16 mm indicator lamps (3-9 V) run from this 5 V rail through a 0.5 A fuse and one MOSFET per lamp
(`NODE_B_INDICATORS_PLAN.md`); the PCA9685 V+ pin is not used with the MOSFET lamp stage.

USB alone (about 500 mA) is not enough: ESP32 with WiFi (~250 mA) + LoRa bursts (120 mA) +
Pico + LEDs. Use a real 5 V supply and keep USB for programming only; do not feed 5 V into
VIN while a USB cable is also powering the board unless the board has back-feed protection.

Decoupling on the breadboard: 10 uF + 100 nF across the LoRa VCC/GND pins, 100 uF across the
5 V rail near the PCA9685.

## 3a. Which pin feeds what (exact parts: robu.in listings)

| ESP32 pin | Feeds | Why |
|---|---|---|
| **3V3** | SX1278 Ra-02, BMP280, DS3231, PCA9685 **VCC**, rain gauge | all of these are 3.3 V parts or accept it; none may see 5 V on its logic pins |
| **5V / VIN** | SD module VCC, Pi Pico **VSYS** | the SD module wants 4.5-5.5 V (it has its own 3.3 V regulator) |

Rough current budget (typical / peak): ESP32 with WiFi 80 / 300 mA, LoRa TX 120 mA (from 3V3),
SD card write 30-100 mA (5 V), Pico 40-100 mA (5 V), five LED channels at ~10 mA 0-50 mA (5 V).
The peak is about 600-700 mA, more than USB's 500 mA: **feed the 5 V pin / VIN from a real 5 V /
2 A supply** and use USB only for programming. The board's own 3.3 V regulator carries about
400 mA at peak; it will run warm, which is normal.

## 4. Per-module notes

Facts below marked (listing) come from the robu.in listing text; (other) from other sellers'
pages for the same board; (chip) from the chip datasheet. robu.in blocks automated access, so
confirm anything critical against the board in your hand.

* **LoRa SX1278 Ra-02 (Ai-Thinker, 433 MHz):** supply 1.8-3.7 V (robu spec table) - **3.3 V only;
  its I/O pins are not 5 V tolerant either**. The shield is marked "ISM 410-525 MHz, PA +18 dBm";
  the firmware's 17 dBm is within that. About 120 mA while transmitting: put 10 uF + 100 nF next
  to its VCC. Yours has header pins soldered on, so it plugs into the breadboard. Pad labels on
  the robu photo (module upright, u.FL socket bottom-left): top row GND, NSS, MOSI, MISO, SCK,
  DIO5, DIO4, GND; bottom row GND, GND, 3.3V, RST, DIO0, DIO1, DIO2, DIO3. We use 3.3V, GND,
  NSS, MOSI, MISO, SCK, RST, DIO0; leave DIO1-5 unconnected. **3.3V, RST and DIO0 are
  neighbours on the bottom row: double-check them.**
  **Antenna:** the module's connector is a **u.FL / IPEX** socket. The robu antenna (SKU 1121334:
  433 MHz, quarter-wave, 3.6 dBi, VSWR < 2.0, 50 ohm) ends in an **SMA male** plug, which can
  not mate with u.FL: you need a **u.FL-to-SMA-female pigtail** (match the connector gender:
  if the antenna is RP-SMA, the pigtail must be RP-SMA). Check the antenna's connector against
  the pigtail's before ordering. Never power the radio without an antenna fitted; screw the
  antenna on first. Keep it away from the breadboard wiring and the Pico, ideally vertical and
  outside any metal box (a bulkhead SMA pigtail through the enclosure wall is the usual way).
* **SD module (robu SKU 11566):** 4.5-5.5 V supply with a 3.3 V regulator on board (listing);
  level-conversion chip on the signal lines (listing; 74LVC125A, other). Supports micro SD
  **up to 2 GB** and micro SDHC **up to 32 GB** (listing): **do not use a 64 GB or larger
  (SDXC) card**. Format FAT32. Needs `farm_profile.json` in the card root. Keep the SPI clock
  modest (the firmware uses 4 MHz); these modules misbehave at high speed.
* **BMP280:** the robu listing is a **BMP280** (supply 1.71-3.6 V, typically 3.3 V; I2C or SPI),
  which is what the firmware drives (chip ID 0x58), so no driver change is needed. **Never give
  it 5 V.** The listing says two board variants ship (plain BMP280 and "HW-611") with the same
  function; the bring-up sketch reads the chip ID and tells you what you got. For I2C: CSB high,
  SDO low gives address 0x76. If it turns out to be a BMP390 see section 7.
* **DS3231 + AT24C32 module (robu):** RTC supply 2.2-5.5 V (listing), so 3.3 V is fine; use
  3.3 V so its I2C pull-ups (normally tied to its VCC) pull to 3.3 V, not 5 V. The robu variant
  is sold **"without cell"**: you fit the battery. These boards usually carry a trickle-charge
  resistor + diode for a rechargeable LIR2032: with a plain CR2032 (not rechargeable) **remove
  that resistor or diode** (or use a LIR2032), otherwise the cell is being charged. The EEPROM is
  at 0x57 by default, the RTC at 0x68.
* **SEN0575 rain gauge (DFRobot Gravity, from the DFRobot wiki):** supply 3.3-5.5 V, current under
  3 mA, I2C or UART selected by the small **I2C / UART slide switch** on the interface board:
  set it to **I2C**. The 4-pin Gravity connector is, in order: **D/T** (I2C SDA, or UART TX),
  **C/R** (I2C SCL, or UART RX), **-** (GND), **+** (3.3 V or 5 V). In I2C mode: D/T -> GPIO 33,
  C/R -> GPIO 32, + -> 3.3 V, - -> GND. Address 0x1D. Resolution 0.28 mm per tip. The tipping
  bucket itself has no electronics (a reed switch); it reaches the small interface board
  through its own cable. **Mount the interface board inside the enclosure** and run only the
  bucket's cable outdoors, so no I2C wiring is exposed; if you do mount the board outdoors,
  keep the I2C cable under 1 m and consider 2.2 k pull-ups at the gauge end.
* **PCA9685 (robu SKU 43740):** the listing describes the Adafruit-style board: power
  terminal for V+ with reverse-polarity protection, outputs up to 6 V, usable from a 3.3 V
  microcontroller, output-enable pin, push-pull or open-drain outputs. Logic supply is
  2.3-5.5 V and the I2C lines have 10 k pull-ups to VCC (other): so **VCC = 3.3 V** keeps the bus
  at 3.3 V. V+ = 5 V for the LEDs. OE tied to GND. The firmware selects push-pull outputs.
* **Pi Pico 2W + 3.5" parallel TFT (ILI9486, resistive touch):** Pico VSYS from the 5 V rail through
  a Schottky diode, display 5V straight from the 5 V rail (not from the Pico's VBUS, which only carries
  5 V with a USB cable plugged in), one common GND. Link to Node B on the Pico's UART1: GP8 (TX) to
  ESP32 GPIO 16, GP9 (RX) from ESP32 GPIO 17. Display pins: RST GP12, CS GP13, RS GP26, WR GP11,
  RD GP10, D0 GP0, D1 GP27, D2-D6 GP2-GP6, D7 GP28. The touch plates share RS + D6 and WR + D7
  (so RS and D7 sit on the analog pins GP26 and GP28). Full table and bring-up scripts:
  `AgroSmart_PicoHMI/README.md`. Free Pico pins: GP1, GP7, GP14-GP22.
* **Status LEDs: one set of five single-colour 5 mm LEDs, sink-wired.** Each LED has its own PCA9685 channel,
  one fixed colour and one panel label; the **pattern** carries the state. Per LED: anode (long leg) -> resistor
  -> 5 V; cathode (short leg) -> the PCA9685 channel pin. The pin goes LOW to light it, so the firmware runs
  with `LED_COMMON_ANODE 1` (the default in `config.h`).

  | Channel | LED / panel label | Resistor | Pattern | Meaning |
  |---|---|---|---|---|
  | CH0 | **green: NODE B** | 220 ohm | breathing | healthy, WiFi up |
  | | | | double blink | healthy, WiFi down |
  | | | | slow blink | warning: low heap or SD nearly full |
  | | | | off | fault (the red lamp is lit instead) |
  | CH1 | **red: FAULT** | 330 ohm | solid | Node B fault (any health fault) |
  | | | | fast blink | Node C actuator hardware fault (outranks solid) |
  | CH2 | **blue: NODE A** | 220 ohm | solid | heard recently |
  | | | | slow blink | heard before, now stale |
  | | | | off | nothing heard since boot |
  | CH3 | **white: NODE C** | 330 ohm | solid | heard recently, pump idle |
  | | | | fast blink | pump running |
  | | | | slow blink | heard before, now stale |
  | | | | off | nothing heard since boot |
  | CH4 | **yellow: ATTENTION** | 330 ohm | solid | operator stop latched (automatic irrigation blocked) |
  | | | | slow blink | Node C battery gate closed (irrigation held back) |
  | | | | off | nothing needs attention |

  Pattern timing: solid = always on; slow blink = 1 Hz (600 ms on, 400 ms off); fast blink = 4 Hz (100 ms on,
  150 ms off); double blink = two 100 ms flashes then a pause (1 s cycle); breathing = 3 s cycle. Green or red is
  always showing something, so a fully dark panel means no power or firmware not running. Channels CH5 to CH15
  are not connected. Colour meanings follow the usual industrial convention (IEC 60073: green normal, red fault,
  yellow attention; from secondary sources). Resistor values are estimates for typical forward voltages (red and
  yellow about 2 V, green about 2.1 V or 3 V for "pure green", blue and white about 3 V) at 5 V, giving roughly
  6 to 13 mA; check them against the datasheet of the LEDs you bought and keep each LED at or below 20 mA. Why sink
  wiring: the PCA9685 push-pull outputs only swing to its VCC (3.3 V here), too little headroom for blue, white or
  pure-green LEDs, so the LEDs are fed from 5 V and the chip only sinks the current (confirm its per-pin sink limit in
  the NXP datasheet). Harness J4: the five channel wires plus one 5 V wire to a 5 V strip on the LED sub-board where
  the five resistors meet; no ground is needed there. The bring-up sketch (key `l`) lights each channel in turn
  and names the LED that should light; key `i` flips the polarity.

## 5. Breadboard routing rules

Group by header side so wires do not cross (typical 30-pin DOIT DevKit V1 layout - confirm
against your board's silkscreen):

* **Right-hand header:** 23, 19, 18, 5, 4 (LoRa), 21, 22 (I2C-0), 17, 16 (Pico). Put the LoRa
  module on this side of the board.
* **Left-hand header:** 35 (LoRa DIO0), 32, 33 (I2C-1), 26, 27, 14, 13 (SD). Put the SD module,
  PCA9685 and rain-gauge connector on this side.
* Keep the SPI wires of each module together and short (under 15 cm); do not run them next to
  the LoRa antenna or the LED wires.
* Run SDA and SCL of one bus side by side, and keep I2C-0 and I2C-1 apart.
* One star point for ground at the ESP32 GND pin; do not daisy-chain ground through modules.

## 6. Before first power

1. Continuity-check every wire in section 1 against this page (multimeter beeper).
2. With the ESP32 unplugged, measure the 5 V and 3.3 V rails for shorts to GND.
3. Confirm nothing on a 3.3 V logic pin touches the 5 V rail.
4. Connect modules in this order, running the bring-up sketch after each pair: LoRa -> SD ->
   I2C-0 (BMP280, DS3231) -> I2C-1 (PCA9685, rain gauge) -> Pico link -> LEDs.

## 7. If the part is not what the firmware expects

| Finding | What to do |
|---|---|
| Pressure sensor is a BMP390 / BMP388 | Tell me: the firmware needs the BMP3xx driver (same bus and address) |
| Rain gauge not seen at 0x1D | Mode switch is on UART, or SDA/SCL swapped |
| BMP280 seen at 0x77 | SDO is tied high; move it to GND, or change the address in `environment_task.cpp` |
| SD card fails to mount | Check CS (27) and MISO (26); try another card; format FAT32 |
| Board will not boot with the SD module plugged in | Should not happen on this pin map (MISO is no longer on GPIO 12). Report it |
