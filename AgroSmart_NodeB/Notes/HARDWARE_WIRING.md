# Node B - hardware wiring (ESP32-WROOM-32)

Single source of truth for how Node B is wired. `pins.h` is the code side of this
page; `tests/test_bringup_pins.py` fails if the two disagree. Older notes in this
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
| **17** (TX2) | Pico link | Pico **GP1** (UART0 RX) | UART2 default pins |
| **16** (RX2) | Pico link | Pico **GP0** (UART0 TX) | UART2 default pins |

Spare and safe for future use: **GPIO 25, 36, 39** (36 and 39 are input-only).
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
| I2C-1 | 0x1D | SEN0575 rain gauge, **only if its mode switch is on I2C** |

## 3. Power plan

Three rails, one common ground.

| Rail | Source | Feeds |
|---|---|---|
| **5 V** | external 5 V / 2 A supply into the ESP32 **VIN** pin | SD module VCC, PCA9685 **V+** (LED supply), Pi Pico **VSYS** |
| **3.3 V** | the ESP32 board's 3V3 pin | LoRa VCC, BMP280 VCC, DS3231 VCC, PCA9685 **VCC**, rain gauge VCC |
| **GND** | one common ground | everything, including the Pico |

Do **not** power the DS3231 or the PCA9685 logic (VCC) from 5 V. Their breakout boards
normally have pull-up resistors tied to their own VCC, which would pull the I2C lines to 5 V:
out of specification for the ESP32's pins and enough to damage the BMP280 (3.6 V maximum).
Both chips run happily from 3.3 V. Only PCA9685 **V+** (the LED supply, separate pin) is 5 V.

USB alone (about 500 mA) is not enough: ESP32 with WiFi (~250 mA) + LoRa bursts (120 mA) +
Pico + LEDs. Use a real 5 V supply and keep USB for programming only; do not feed 5 V into
VIN while a USB cable is also powering the board unless the board has back-feed protection.

Decoupling on the breadboard: 10 uF + 100 nF across the LoRa VCC/GND pins, 100 uF across the
5 V rail near the PCA9685.

## 4. Per-module notes

* **LoRa SX1278 (433 MHz):** 3.3 V only - 5 V destroys it. Antenna attached before power.
  Keep the antenna away from the breadboard wiring and the Pico.
* **SD module:** a 6-pin breadboard SD module (regulator + level shifter on board) wants 5 V on
  VCC. Format the card FAT32. Needs `farm_profile.json` in the card root.
* **BMP280:** CSB high, SDO low. Check the chip marking: this firmware drives a **BMP280**
  (chip ID 0x58). A BMP390 needs a different driver (see section 7).
* **DS3231:** VCC 3.3 V. If the board is a ZS-042 with a plain CR2032 (non-rechargeable), remove
  the charging resistor or diode next to the battery holder.
* **SEN0575 rain gauge:** set its mode switch to **I2C**. In I2C mode the data pin is SDA and the
  clock pin is SCL (on the board the two signal pins are labelled with a shared function such as
  "D/R" and "C/T": the one carrying the clock is SCL - confirm on the silkscreen or the DFRobot
  wiki). Address 0x1D. Power 3.3 V. Keep the cable short (under 1 m is safe at 100 kHz); for a
  long cable add 2.2 k pull-ups at the gauge end and expect to lower the bus speed.
* **PCA9685:** VCC 3.3 V (logic), V+ 5 V (LEDs), OE tied to GND.
* **Pi Pico 2W:** power on VSYS (5 V) and GND; GP0/GP1 cross-wired to the ESP32 as in section 1;
  the display and touch controller are wired on the Pico only (see `NodeB_Display_Pi_Pico/main.py`).
* **3 RGB LEDs (4 legs):** CH0-2 = LED0 R, G, B; CH3-5 = LED1; CH6-8 = LED2. One resistor per
  colour leg: about 330 ohm for red, 220 ohm for green and blue at 5 V. Common leg: to GND for a
  common-cathode LED, to 5 V for a common-anode LED (the bring-up sketch shows which you have).
  **The firmware does not drive these as RGB yet:** `led_task.cpp` still assigns channels 0-7 as
  eight separate single-colour indicators. The LEDs will light in odd colours but nothing is
  harmed. RGB support follows once the polarity is known.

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
