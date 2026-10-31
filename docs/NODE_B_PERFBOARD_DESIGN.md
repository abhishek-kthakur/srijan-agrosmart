# Node B (PRAGYA) - perfboard design for the 3D-printed enclosure

Status: **design proposal**. It follows the **present LED architecture** (PCA9685 + five single-colour LEDs, no panel lamps or
buzzer; those are a separate vote in `NODE_B_INDICATORS_PLAN.md`). Pin map, module list and supplies come from
`pins.h` and `HARDWARE_WIRING.md`. Items marked **TO CONFIRM** need a measurement or a dimension from you.

## 1. What goes on the board

| Module | Interface | Supply | Pins (ESP32 GPIO) |
|---|---|---|---|
| ESP32-WROOM-32 DevKit | - | 5 V on VIN | - |
| LoRa SX1278 Ra-02 | SPI (VSPI) | 3.3 V only | SCK 18, MISO 19, MOSI 23, NSS 5, RST 4, DIO0 35 |
| SD card module | SPI (HSPI) | 5 V (own 3.3 V regulator) | SCK 14, MOSI 13, MISO 26, CS 27 |
| BMP280 | I2C-0, 0x76 | 3.3 V only | SDA 21, SCL 22 |
| DS3231 + EEPROM | I2C-0, 0x68 / 0x57 | 3.3 V (coin cell fitted) | SDA 21, SCL 22 |
| PCA9685 | I2C-1, 0x40 | VCC 3.3 V, V+ 5 V | SDA 33, SCL 32 |
| SEN0575 rain gauge interface board | I2C-1, 0x1D | 3.3 V | SDA 33, SCL 32 |
| Pi Pico 2W + 3.5" TFT display | UART2 | 5 V on VSYS (display 5V from the rail) | TX 17 to Pico GP9, RX 16 from Pico GP8 |
| 5 single-colour LEDs (green, red, blue, white, yellow) + 5 resistors; see `HARDWARE_WIRING.md` section 4 | PCA9685 channels 0 to 4 (sink drive) | anodes via resistors from the 5 V rail | - |

Spare ESP32 pins kept free for later: GPIO 25, 36, 39.

## 2. Which parts need direct contact with the environment

The enclosure is a sealed 3D-printed box. Most electronics stay inside; these parts cannot, and each gets a defined
treatment.

| Part | Needs | Treatment |
|---|---|---|
| **LoRa antenna** | open air, away from metal and noise | SMA bulkhead through the wall, u.FL-to-SMA pigtail inside, antenna vertical outside; RF keep-out on the board (section 5) |
| **Rain gauge (tipping bucket)** | outdoors | only the bucket's cable (a reed switch, no electronics) leaves the box, through a cable gland with a drip loop; the interface board stays inside (as already specified) |
| **BMP280 (air pressure and temperature)** | ambient pressure; air temperature that is not the box's own | **needs a decision (section 2.1)** |
| **TFT display and touch** | visible and pressable | front window with a gasket; the touch layer needs a thin flexible film, not rigid glass (section 7) |
| **Status LEDs** | visible from outside | light pipes or diffusers through the panel; LEDs on a small sub-board behind them |
| **SD card** | a person can swap it | service hatch with a gasket, or card access inside the box (section 7) |
| **ESP32 USB port** | programming | sealed cap, or keep the box open for programming |
| **Battery input** | cable from outside | cable gland and an internal connector; fuse and isolator inside reach |
| **Pressure vent** | equalise pressure and humidity | breathable IP-rated vent membrane on the lower wall |

Everything else (ESP32, PCA9685, DS3231, buck converters, fuses, perfboard) stays inside, protected.

### 2.1 BMP280 placement

A sealed box with warm electronics reads **too warm** for air temperature, and Node B uses air temperature in its
water-balance calculation. Options:

| Option | Pressure | Air temperature | Verdict |
|---|---|---|---|
| inside the box, with a vent, away from the buck and ESP32 | correct (through the vent) | biased warm by the electronics | acceptable for a first build; mark the bias |
| **small remote board on a 4-wire cable in a ventilated shield outside the box** | correct | representative | recommended; keep the cable at most about 1 m on I2C-0 and share it with the DS3231 |

Either way the sensor needs a vented path to outside air, must never be coated, and must be kept away from the buck
converter and the ESP32. **TO CONFIRM** which option the team chooses (the board carries a 4-pin header for the remote board either way).

### 2.2 Materials and sealing

* Print in **ASA or PETG**, not PLA (PLA softens at about 55 to 60 C, and a closed dark box in the sun gets hotter than the air).
* Wall at least 2.5 to 3 mm; a gasket groove (silicone cord or printed TPU) on the lid; screw bosses with heat-set inserts.
* Light colour, mounted in shade if possible; no condensation path onto the board (the vent and a small desiccant pack).
* **Conformal coating** on the finished perfboard (acrylic type), masking the BMP280 opening, the RTC cell holder, all
  connectors, the LoRa antenna socket and the SD slot.

## 3. Power design

### 3.1 Source and protection chain

```
 12.8 V LiFePO4 (10 V to 14.6 V)
   |
 J1 battery connector (2-pole, locking)
   |
 F1  2 A fuse (slow-blow, in a holder you can reach)
   |
 SW1 isolator switch (rated for at least 3 A DC)  -- or a removable fuse used as the isolator
   |
 D1  reverse-polarity Schottky diode (5 A class, 40 V) in series  [drop about 0.4 V; or a P-channel MOSFET ideal diode]
   |
 TVS across the line after D1: 15 V standoff, about 600 W class
   |
 C1  bulk capacitor 470 uF to 1000 uF, 25 V, at the buck input
   |
 U1  buck converter 12.8 V -> 5.10 V, at least 3 A, input rating at least 30 V
   |
 5 V rail
```

* The main current path is 20 AWG or thicker (the 12 V side is under about 0.5 A at the documented peak, the 5 V side under about 1 A): use solid
  wire jumpers along the copper side, **not** thin solder bridges.
* U1: a module of the LM2596 class is acceptable (Node C uses the same); adjust to **5.10 V on the bench before anything is
  plugged in** and re-check under load.
* **Over-voltage protection on the 5 V rail:** a 5 V TVS diode close to the rail, so a failed (shorted) buck cannot put 12 V
  on the ESP32, SD module and Pico.

### 3.2 5 V distribution

| Branch | Feeds | Protection / parts |
|---|---|---|
| to ESP32 VIN | the DevKit regulator (and so the 3.3 V pins) | Schottky diode in series so a USB cable cannot back-feed the rail; 100 uF + 100 nF at VIN |
| to SD module | VCC | 100 nF + 10 uF at the pins |
| to Pico VSYS | Pi Pico 2W and the TFT | Schottky diode in series, so the Pico's USB port and this rail cannot back-feed each other; 100 uF at the connector |
| to PCA9685 V+ | the board's V+ terminal | not used by the sink-wired LEDs; connect for completeness with 100 nF |
| to the LED sub-board | J4 5 V pin: the five LED resistors meet on a 5 V strip there | 100 nF on the sub-board; the chip only sinks the LED current |

### 3.3 3.3 V rail: two options (TO CONFIRM)

The DevKit's own 3.3 V regulator feeds the ESP32 itself **and** the 3V3 pin. The documented peak budget is about 400 mA, so it
runs warm.

| Option | Description | Verdict |
|---|---|---|
| **P1: as built** | LoRa, BMP280, DS3231, PCA9685 VCC and the rain-gauge board all from the ESP32 **3V3 pin** | simplest; keep the LoRa supply decoupled (10 uF + 100 nF at its VCC) and measure the DevKit regulator temperature on the bench |
| **P2: separate peripheral rail (recommended)** | a small 3.3 V buck converter (1 A class) from the 5 V rail feeds LoRa, BMP280, DS3231, PCA9685 VCC and the rain-gauge board; the ESP32's own regulator feeds only the ESP32 | isolates LoRa's 120 mA transmit bursts from the ESP32, lowers the DevKit regulator heat; the ESP32 **3V3 pin is then left unconnected** (never tie two 3.3 V sources together) |

### 3.4 Current budget (estimate, from the figures in `HARDWARE_WIRING.md`; measure on the bench)

| Load | Typical | Peak | Rail |
|---|---|---|---|
| ESP32 with WiFi | 80 mA | 300 mA | via the DevKit regulator |
| LoRa transmit | - | 120 mA | 3.3 V |
| SD card write | 30 mA | 100 mA | 5 V |
| Pi Pico + TFT | 40 mA | 100 mA | 5 V |
| 5 status LEDs (all five at most about 60 mA) | about 20 mA | about 60 mA | 5 V (sunk by the PCA9685) |
| BMP280, DS3231, PCA9685 chip, rain gauge | under 15 mA | about 25 mA | 3.3 V |

The 5 V rail peak is about 0.6 to 0.7 A, well inside a 3 A buck converter. With P2, a few tens of mA are saved at 5 V and the
heat moves from the DevKit to a small buck module.

### 3.5 Grounding

* **One star ground** at the buck output negative terminal (which is the battery negative): every return meets there.
* A short, thick ground bus runs along the whole board; digital modules tap it, the buck input and output grounds stay
  close together, and the LoRa module has its own short ground tap.
* No ground wire daisy-chained through modules (as already specified for the breadboard).

### 3.6 Test points (so power can be checked without probing parts)

TP1 battery after F1, TP2 5 V rail, TP3 3.3 V (peripheral rail with P2, or the ESP32 3V3 pin with P1), TP4 GND (two, one at each
end of the board). Optional: a small green LED with 1 kohm on the 5 V rail as a "power present" indicator.

## 4. Connectors (so every module and every outside cable can be unplugged)

| Ref | Signals | Wire to |
|---|---|---|
| J1 | BATT+, BATT- | battery cable through a gland |
| J2 | I2C-0 remote sensor: 3V3, GND, SDA (GPIO 21), SCL (GPIO 22) | remote BMP280 board (or fitted inside) |
| J3 | I2C-1 rain gauge: 3V3, GND, SDA (GPIO 33), SCL (GPIO 32) | rain-gauge interface board (inside); bucket cable to that board through a gland |
| J4 | LED harness: PCA9685 channels 0 to 4 (five wires) + one 5 V wire | LED sub-board behind the panel |
| J5 | HMI link: 5 V, GND, ESP32 TX (GPIO 17) to Pico GP9, ESP32 RX (GPIO 16) from Pico GP8 | Pico + TFT on the panel |
| J6 | SD module (sockets): 5 V, GND, MISO 26, MOSI 13, SCK 14, CS 27 | SD module |
| J7 | LoRa module (sockets): 3.3 V, GND, NSS 5, MOSI 23, MISO 19, SCK 18, RST 4, DIO0 35 | Ra-02 |
| J8 | DS3231 module (sockets): 3V3, GND, SDA 21, SCL 22 | RTC module |
| J9 | PCA9685 module (sockets): VCC, GND, SDA 33, SCL 32, OE to GND, V+ | PCA9685 |
| J10 | spare: GPIO 25, GPIO 36, GPIO 39, 3V3, GND | reserved |

Use sockets (female headers) for the ESP32, LoRa, SD, DS3231 and PCA9685 so any module can be replaced. Use locking connectors
(JST-XH or screw terminals) for the cables that leave the board. Label every connector on the silkscreen side with pen or
a label.

The five LED resistors (220 or 330 ohm per LED, table in `HARDWARE_WIRING.md` section 4) go **on the small LED sub-board**, between the
5 V strip and each anode, so the harness carries the raw PCA9685 outputs and each LED is protected on its own board.

## 5. Perfboard layout

The complete drawings are in `docs/drawings/` (see its `README.md`): top view, solder-side wiring, elevations, enclosure plan
and section, exploded view, system block diagram, power schematic, connector harness, migration map and a 1 : 1 template.
They are generated from one data model and checked against `pins.h`.

Board: **double-sided perfboard 100 x 150 mm**, four M3 holes 4 mm from each corner. **TO CONFIRM** against the inner size of
the 3D-printed enclosure (the drawings assume an interior of 120 x 160 x 55 mm).

| Zone | Contents (board coordinates in mm, origin top-left, component side) |
|---|---|
| L (top) | PCA9685 at (6, 6), 62.5 x 25.4; LoRa Ra-02 at (74, 6) in the RF corner with a 30 x 36 keep-out |
| S (strip) | J4 LED harness at (6, 46); J5 HMI at (24, 46); I2C-1 and LED wiring channel |
| D (middle) | DS3231 at (6, 56); J2 BMP at (32, 64); J3 rain at (32, 80); ESP32 at (44, 62) with USB at the right edge; micro-SD at (6, 98); J10 spare at (54, 96); U2 3.3 V buck at (76, 100) |
| P (bottom) | U1 buck at (8, 128); C1, TVS1, D1, F1 along the bottom; J1 battery input at (88, 136) |

Placement rules:

1. **Power zone** at the bottom, **RF corner** at the top right: about 100 mm apart, so the buck inductor can not couple into the
   receiver; no other wires or parts inside the RF keep-out.
2. **ESP32 in the middle**, USB at the right edge facing the enclosure's USB opening. Its top header row carries the LoRa,
   I2C-0 and UART signals (toward the top and left), its bottom row carries the SD, I2C-1 and DIO0 signals.
3. SPI wires of each module together and short; I2C-0 and I2C-1 kept apart; SDA and SCL of one bus side by side.
4. Decoupling at each module's supply pins: 10 uF + 100 nF at LoRa; 100 nF at every I2C part; 100 uF at the 5 V entry points.
5. Ground: buses along the left edge, right edge and bottom, detoured around the four corner holes, with a single star point at
   U1 OUT-; every module ground is a short spur to the nearest bus.
6. Main current paths in 20 AWG solid wire, not solder bridges; signal wiring in 26 to 28 AWG insulated wire on the solder side.
7. Keep the DS3231 cell holder and the BMP280 opening free of flux and coating.
8. Print `PB-10_template_1to1.svg` at 100 % and check the layout against the real modules before soldering.

## 6. Migration order: breadboard to perfboard

**Rule:** the breadboard stays intact and working until the perfboard has passed everything. Move **one section at a time**,
test it with the bring-up sketch (`AgroSmart_BringUp_NodeB`), and if a section fails, plug that module back into the
breadboard and continue.

| Step | What | Test before the next step |
|---|---|---|
| 0 | **Freeze the baseline.** Run the bring-up sketch on the breadboard: all PASS. Photograph and write down the wiring; tag the firmware. Fix the connector scheme (section 4) and the 3.3 V option (P1 or P2) | the bring-up summary table is all PASS and saved |
| 1 | **Power section on the perfboard, with nothing attached.** J1, F1, SW1, D1, TVS, C1, U1 (and U2 for P2), the 5 V TVS, test points | with a current-limited bench supply: reverse-polarity test, no-load 5.10 V, 1 A dummy load for 10 minutes (no overheating), 14.6 V and 10 V inputs, ripple |
| 2 | **ESP32 on its socket** with the VIN diode and decoupling; feed it from the new 5 V rail; flash and open the serial monitor | boots, prints the boot report; measure 3V3; on P1 note the regulator temperature |
| 3 | **I2C-0**: DS3231 socket and the BMP280 header (J2) | bring-up scan shows 0x68, 0x57, 0x76 |
| 4 | **I2C-1 and the status LEDs**: PCA9685 socket, rain-gauge header (J3), LED harness (J4) and the LED sub-board | scan shows 0x40, 0x1D; bring-up LED test (key `l`, then `i`) lights each of the five LEDs in turn and checks the polarity |
| 5 | **SD module** on HSPI | bring-up SD test passes; a test file is written and read back |
| 6 | **LoRa Ra-02** on VSPI with the antenna fitted first | bring-up radio check passes; a link to Node A or Node C works; note the RSSI against the breadboard at the same distance |
| 7 | **Pico + TFT** over the HMI link (J5) | the display shows live data; the three buttons send their commands |
| 8 | **Integration**: production firmware on the battery; 24-hour bench run | no reset, no `stale` warnings, heap and stack steady; boot report as in `NODE_B_BENCH_TEST.md` |
| 9 | **Finish**: conformal coating (masked), install in the enclosure, repeat the bring-up and a radio test in place | all PASS in the enclosure |

Why this order: the **power section comes first** because a fault there damages everything else; the **ESP32 next**, so every
later step can be tested from software; the **buses from simplest to most involved** (I2C-0, then I2C-1 with the LEDs, then
the SD card); **LoRa after the digital parts are stable**, so a radio problem is not confused with a layout problem and
so RSSI can be compared with the breadboard; the **Pico last**, because it is a separate board with the longest harness.

## 7. Enclosure interface list (what the 3D design needs)

| Feature | Detail |
|---|---|
| Antenna | SMA bulkhead hole (check the connector's thread size); wall thick enough to clamp; O-ring or gasket |
| Cable glands | battery cable; rain-gauge bucket cable; the remote BMP280 cable if used (check PG7 or PG9 sizes against the cables) |
| TFT window | opening sized to the active area plus a gasket frame; **thin flexible clear film** over the touch layer so a finger can press through it, sealed at the edge (a rigid window blocks a resistive touch) |
| LED light pipes | five small holes for light pipes or lenses, aligned with the sub-board LEDs; label them NODE B, FAULT, NODE A, NODE C, ATTENTION |
| SD card | internal access with the lid open, or a gasketed service hatch; SDHC up to 32 GB only |
| USB | sealed cap or internal access |
| Vent | breathable membrane on a lower wall, away from the BMP280 opening if the sensor is inside |
| Mounting | standoff bosses for the perfboard (M3 inserts), the Pico + TFT module and the LED sub-board; wall or pole mounting lugs |
| Lid seal | gasket groove; screws with inserts |

## 8. Parts for the perfboard (beyond the modules already owned)

Perfboard 100 x 150 mm double-sided (two); M3 standoffs and screws; female header strips (for sockets); male header strips;
JST-XH or screw terminals for J1 to J10; locking battery connector; fuse holder and 2 A slow-blow fuse; isolator switch
(3 A DC or more); Schottky diodes (5 A class for D1, 1 A class for the VIN and VSYS feeds); TVS diodes (15 V class for the input,
5 V class for the rail); electrolytic capacitors 470 uF to 1000 uF 25 V, 100 uF 16 V (several); ceramic capacitors 100 nF and
10 uF; 3.3 V buck module (option P2); u.FL-to-SMA pigtail and SMA bulkhead; hook-up wire 20 AWG (power) and 24 to 26 AWG
(signals) in several colours; heat-shrink; cable glands; breathable vent; gasket material; conformal coating spray.

## 9. Risks

| Risk | Handling |
|---|---|
| buck converter noise reaches the LoRa receiver | distance, separate ground tap, the 3.3 V option P2, RSSI comparison in step 6 |
| the DevKit's 3.3 V regulator overheats at peak | option P2; measure the temperature in step 2 and in the 24-hour run |
| BMP280 temperature biased by the box | remote board in a vented shield (section 2.1) |
| a wiring error on the permanent board | step-by-step build, continuity checks, the breadboard kept as fallback |
| a thin solder bridge on the power path | 20 AWG wire jumpers for the main current |
| water entry through glands, window or vent | rated glands, gasket groove, drip loops, vent membrane, a bench water-spray test of the empty box |
| the lid hides the status LEDs from the sun | light pipes; check visibility in daylight on the first print |

## 10. What I need from you to finalise the layout

1. The **inner dimensions** of the 3D-printed enclosure and the panel (so the perfboard size and standoff positions can be fixed).
2. The **3.3 V option** (P1 as built, P2 separate rail).
3. The **BMP280 placement** (inside with a vent, or the remote board).
4. How the **SD card** is accessed (open lid or a hatch) and how the **USB** is accessed.
5. The exact **modules in your hand** (the module photos or the product pages, especially the buck converter and the isolator switch),
   so the footprints in the layout match the real parts.
