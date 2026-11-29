# Reference circuits

Module-level circuits of every SRIJAN node: the basis for a PCB layout. One sheet per node, with the parts, every connection and the protection around each supply. The sheets, the connection tables and the parts lists below are generated from the same model by `tools/gen_reference_circuits.py`, which also checks them (see [Checks](#checks)). Do not edit the SVG files by hand.

| Sheet | Content |
|---|---|
| [RC-00](RC-00_system_overview.svg) | System overview |
| [RC-01](RC-01_node_a.svg) | Node A - field sensor |
| [RC-02](RC-02_node_b.svg) | Node B - gateway and decision engine |
| [RC-03](RC-03_hmi.svg) | PRAGYA HMI - Pico 2 W and touch display |
| [RC-04](RC-04_node_c.svg) | Node C - water controller |

## How to read the sheets

* **Net labels.** Two labels with the same name are one connection, exactly as if a wire joined them. Rails (red, bold) start with `+`; the ground symbol is `GND`.
* **Modules.** The ESP32 DevKit, LoRa, MAX485, GPS, SD, sensor and relay boards are drawn as modules with the pin names printed on them. On the PCB each sits on headers or a module footprint; check every footprint against the module in hand, because breakout boards of the same name differ in pin order.
* **Orange** marks a part or value added or changed for the PCB that is not in the current wiring documents (protection, decoupling, the Node A level shift, standard resistor values). Everything else follows [`docs/hardware`](../hardware/) and, for Node B, the perfboard design.
* **GPIO numbers** on the ESP32 symbols are read from each node's `pins.h`, so the sheet changes when the firmware pin map changes.

## Rails

| Rail | Nominal | Designed band | Where |
|---|---|---|---|
| `+12V` | 12.80 V | 10.00-14.60 V | battery positive at the connector |
| `+12V_FU` | 12.80 V | 10.00-14.60 V | after the fuse |
| `+12V_SW` | 12.80 V | 10.00-14.60 V | after the switch (Node C: after the E-stop: relay contacts, INA219) |
| `+12V_F` | 12.40 V | 9.60-14.20 V | protected feed after the reverse-polarity diode (Node A probe, buck inputs) |
| `+12V_P` | 12.40 V | 9.60-14.20 V | Node B protected 12 V (buck input) |
| `+5V` | 5.10 V | 4.95-5.25 V | buck output, set to 5.10 V |
| `+5V_ESP` | 4.75 V | 4.55-4.95 V | after a Schottky diode, to the ESP32 VIN pin |
| `+5V_HMI` | 4.75 V | 4.55-4.95 V | Node B, after a Schottky, to the display |
| `+3V3` | 3.30 V | 3.20-3.40 V | the ESP32 DevKit's own regulator (3V3 pin) |
| `+3V3_P` | 3.30 V | 3.20-3.40 V | Node B peripheral rail from buck U2 |

## RC-01 Node A - field sensor

![RC-01](RC-01_node_a.svg)

### Connections

| Net | Connected pins |
|---|---|
| `+12V` | J2.+, F1.1 |
| `+12V_FU` | F1.2, S1.1 |
| `+12V_SW` | S1.2, D1.A |
| `+12V_F` | J1.V+, D1.K, U1.IN+, TVS1.K, C1.+, TP1.1 |
| `+5V` | A3.VCC, U1.OUT+, TP2.1, TVS2.K, D2.A |
| `+5V_ESP` | A1.VIN, D2.K, C2.+, C3.1 |
| `+3V3` | A1.3V3, A2.3.3V, C5.+, C6.1, A4.VCC, TP3.1 |
| `GND` | A1.GND, A2.GND, C5.-, C6.2, A4.GND, A3.GND, R2.2, J1.GND, D5.K, D6.K, D7.K, D8.K, J2.-, U1.IN-, U1.OUT-, TVS1.A, C1.-, TVS2.A, C2.-, C3.2, TP4.1 |
| `GPS_RXD` | A1.IO13, A4.RX |
| `GPS_TXD` | A1.IO32, A4.TX |
| `LED_G` | A1.IO26, R4.1 |
| `LED_G_A` | R4.2, D6.A |
| `LED_R` | A1.IO33, R6.1 |
| `LED_R_A` | R6.2, D8.A |
| `LED_W` | A1.IO25, R3.1 |
| `LED_W_A` | R3.2, D5.A |
| `LED_Y` | A1.IO27, R5.1 |
| `LED_Y_A` | R5.2, D7.A |
| `LORA_DIO0` | A1.IO2, A2.DIO0 |
| `LORA_MISO` | A1.IO19, A2.MISO |
| `LORA_MOSI` | A1.IO23, A2.MOSI |
| `LORA_NSS` | A1.IO5, A2.NSS |
| `LORA_RST` | A1.IO14, A2.RST |
| `LORA_SCK` | A1.IO18, A2.SCK |
| `RF_ANT` | A2.ANT, ANT1.1 |
| `RS485_A` | A3.A, J1.A |
| `RS485_B` | A3.B, J1.B |
| `RS485_DI` | A1.IO17, A3.DI |
| `RS485_DIR` | A1.IO4, A3.DE, A3./RE |
| `RS485_RO5` | A3.RO, R1.2 |
| `RS485_RX` | A1.IO16, R1.1, R2.1 |

### Parts

| Ref | Part | Value / rating | Qty |
|---|---|---|---|
| A1 | ESP32 DevKit V1 | ESP32-WROOM-32, 30-pin, 2 x 15 headers | 1 |
| A4 | GPS NEO-6M / M8N | patch antenna, UART 9600 baud | 1 |
| A2 | LoRa SX1278 Ra-02 | Ai-Thinker Ra-02, 433 MHz, 3.3 V only | 1 |
| A3 | MAX485 RS-485 module | MAX485, VCC 4.75-5.25 V (5 V logic) | 1 |
| J2 | Battery | 12 V, 2-pole | 1 |
| J1 | Soil probe | screw terminal, 4-pole | 1 |
| U1 | Buck 12 V -> 5 V | LM2596 module, set 5.10 V (rec.) | 1 |
| F1 | Fuse with holder | 1 A slow (rec.) | 1 |
| S1 | Power switch (panel) | SPST 2 A (rec.) | 1 |
| D2 | Schottky diode 40 V 1 A (USB back-feed) | SS14 (rec.) | 1 |
| D1 | Schottky diode 40 V 3 A (reverse polarity) | SS34 (rec.) | 1 |
| TVS1 | TVS diode 15 V 600 W | SMBJ15A (rec.) | 1 |
| TVS2 | TVS diode 5 V 600 W | SMBJ5.0A (rec.) | 1 |
| C6, C3 | Capacitor, ceramic X7R | 100 nF (rec.) | 2 |
| C1 | Capacitor, electrolytic | 100 uF 25 V (rec.) | 1 |
| C2 | Capacitor, electrolytic | 100 uF 10 V (rec.) | 1 |
| C5 | Capacitor, electrolytic | 100 uF 10 V | 1 |
| R1 | Resistor | 1.0 k 1% (rec.) | 1 |
| R2 | Resistor | 2.0 k 1% (rec.) | 1 |
| R3 | Resistor | 68 R (rec.) | 1 |
| R4, R5, R6 | Resistor | 220 R (rec.) | 3 |
| D5 | LED 5 mm | white | 1 |
| D6 | LED 5 mm | green | 1 |
| D7 | LED 5 mm | yellow | 1 |
| D8 | LED 5 mm | red | 1 |
| ANT1 | Antenna 433 MHz | quarter-wave, SMA, with u.FL-SMA pigtail | 1 |
| TP1, TP2, TP3, TP4 | Test point | loop / pad | 4 |

## RC-02 Node B - gateway and decision engine

![RC-02](RC-02_node_b.svg)

### Connections

| Net | Connected pins |
|---|---|
| `+12V` | J1.+, F1.1 |
| `+12V_FU` | F1.2, TP1.1, SW1.1 |
| `+12V_SW` | SW1.2, D1.A |
| `+12V_P` | D1.K, U1.IN+, TVS1.K, C1.+ |
| `+5V` | A3.VCC, C7.1, C8.1, J4.5V, R11.1, R12.1, R13.1, R14.1, R15.1, U1.OUT+, TVS2.K, TP2.1, D2.A, D3.A, U2.IN+ |
| `+5V_ESP` | A1.VIN, D2.K, C2.+, C6.1 |
| `+5V_HMI` | J5.5V, D3.K, C4.+ |
| `+3V3_P` | A2.3.3V, C3.1, C9.1, J2.3V3, A4.VCC, J3.+, A5.VCC, U2.OUT+, TP3.1 |
| `GND` | A1.GND, A2.GND, C3.2, C9.2, A3.GND, C7.2, C8.2, J2.GND, A4.GND, J3.-, A5.GND, A5.OE, J5.GND, J1.-, U1.IN-, U1.OUT-, TVS1.A, C1.-, TVS2.A, C2.-, C6.2, C4.-, U2.IN-, U2.OUT-, TP4.1 |
| `I2C0_SCL` | A1.IO22, J2.SCL, A4.SCL |
| `I2C0_SDA` | A1.IO21, J2.SDA, A4.SDA |
| `I2C1_SCL` | A1.IO32, J3.C/R, A5.SCL |
| `I2C1_SDA` | A1.IO33, J3.D/T, A5.SDA |
| `LED0_A` | R11.2, D11.A |
| `LED1_A` | R12.2, D12.A |
| `LED2_A` | R13.2, D13.A |
| `LED3_A` | R14.2, D14.A |
| `LED4_A` | R15.2, D15.A |
| `LED_CH0` | A5.CH0, J4.CH0, D11.K |
| `LED_CH1` | A5.CH1, J4.CH1, D12.K |
| `LED_CH2` | A5.CH2, J4.CH2, D13.K |
| `LED_CH3` | A5.CH3, J4.CH3, D14.K |
| `LED_CH4` | A5.CH4, J4.CH4, D15.K |
| `LORA_DIO0` | A1.IO35, A2.DIO0 |
| `LORA_MISO` | A1.IO19, A2.MISO |
| `LORA_MOSI` | A1.IO23, A2.MOSI |
| `LORA_NSS` | A1.IO5, A2.NSS |
| `LORA_RST` | A1.IO4, A2.RST |
| `LORA_SCK` | A1.IO18, A2.SCK |
| `PILINK_RX` | A1.IO16, J5.RX |
| `PILINK_TX` | A1.IO17, J5.TX |
| `RF_ANT` | A2.ANT, ANT1.1 |
| `SD_CS` | A1.IO27, A3.CS |
| `SD_MISO` | A1.IO26, A3.MISO |
| `SD_MOSI` | A1.IO13, A3.MOSI |
| `SD_SCK` | A1.IO14, A3.SCK |
| not connected | A1.3V3, A5.V+ |

### Parts

| Ref | Part | Value / rating | Qty |
|---|---|---|---|
| A4 | DS3231 RTC | + AT24C32, CR2032 holder | 1 |
| A1 | ESP32 DevKit V1 | ESP32-WROOM-32, 30-pin, 2 x 15 headers | 1 |
| A2 | LoRa SX1278 Ra-02 | Ai-Thinker Ra-02, 433 MHz, 3.3 V only | 1 |
| A5 | PCA9685 LED driver | 16-ch PWM, I2C 0x40, CH5-15 unused | 1 |
| A3 | micro-SD module | 5 V, on-board LDO + level buffer | 1 |
| J2 | BMP280 | 4-pin header to the sensor | 1 |
| J1 | Battery | LiFePO4, 2-pole locking | 1 |
| J5 | HMI link | 1 x 4, to the Pico (RC-03) | 1 |
| J4 | LED harness | 1 x 6, to the panel | 1 |
| J3 | Rain gauge | SEN0575, I2C mode | 1 |
| U1 | Buck 12 V -> 5 V | >= 3 A, set 5.10 V | 1 |
| U2 | Buck 5 V -> 3.3 V | >= 1 A, 3.3 V out | 1 |
| F1 | Fuse with holder | 2 A slow | 1 |
| SW1 | Isolator switch (panel) | isolator 3 A | 1 |
| D2, D3 | Schottky diode 40 V 1 A | SS14 | 2 |
| D1 | Schottky diode 40 V 5 A (reverse polarity) | SS54 | 1 |
| TVS1 | TVS diode 15 V 600 W | SMBJ15A | 1 |
| TVS2 | TVS diode 5 V 600 W | SMBJ5.0A | 1 |
| C3, C7 | Capacitor, ceramic X5R | 10 uF | 2 |
| C9, C8, C6 | Capacitor, ceramic X7R | 100 nF | 3 |
| C1 | Capacitor, electrolytic | 470 uF 25 V | 1 |
| C2, C4 | Capacitor, electrolytic | 100 uF 10 V | 2 |
| R11, R13 | Resistor | 220 R | 2 |
| R12, R14, R15 | Resistor | 330 R | 3 |
| D11 | LED 5 mm | green | 1 |
| D12 | LED 5 mm | red | 1 |
| D13 | LED 5 mm | blue | 1 |
| D14 | LED 5 mm | white | 1 |
| D15 | LED 5 mm | yellow | 1 |
| ANT1 | Antenna 433 MHz | quarter-wave, SMA, with u.FL-SMA pigtail | 1 |
| TP1, TP2, TP3, TP4 | Test point | loop / pad | 4 |

## RC-03 PRAGYA HMI - Pico 2 W and touch display

![RC-03](RC-03_hmi.svg)

### Connections

| Net | Connected pins |
|---|---|
| `+5V_HMI` | A1.VSYS  (39), A2.5V, J1.5V |
| `GND` | A1.GND  (38), A2.GND, J1.GND |
| `LCD_CS` | A1.GP13  (17), A2.CS |
| `LCD_D0` | A1.GP0  (1), A2.D0 |
| `LCD_D1` | A1.GP27  (32), A2.D1 |
| `LCD_D2` | A1.GP2  (4), A2.D2 |
| `LCD_D3` | A1.GP3  (5), A2.D3 |
| `LCD_D4` | A1.GP4  (6), A2.D4 |
| `LCD_D5` | A1.GP5  (7), A2.D5 |
| `LCD_D6` | A1.GP6  (9), A2.D6  (touch A) |
| `LCD_D7` | A1.GP28  (34), A2.D7  (touch B) |
| `LCD_RD` | A1.GP10  (14), A2.RD |
| `LCD_RS` | A1.GP26  (31), A2.RS  (touch A) |
| `LCD_RST` | A1.GP12  (16), A2.RST |
| `LCD_WR` | A1.GP11  (15), A2.WR  (touch B) |
| `PILINK_RX` | A1.GP8 TX  (11), J1.RX |
| `PILINK_TX` | A1.GP9 RX  (12), J1.TX |

### Parts

| Ref | Part | Value / rating | Qty |
|---|---|---|---|
| A2 | 3.5" TFT 480 x 320 | ILI9486, 8-bit parallel, resistive touch | 1 |
| A1 | Raspberry Pi Pico 2 W | RP2350 + CYW43439; (n) = physical pin | 1 |
| J1 | Link from Node B | 1 x 4, cable to J5 on RC-02 | 1 |

## RC-04 Node C - water controller

![RC-04](RC-04_node_c.svg)

### Connections

| Net | Connected pins |
|---|---|
| `+12V` | J1.+, F1.1 |
| `+12V_FU` | F1.2, S1.1 |
| `+12V_SW` | K1.COM1, K1.COM2, A4.Vin+, A4.Vin-, S1.2, TP1.1, TVS1.K, C1.+, D1.A |
| `+12V_F` | D1.K, U1.IN+, C8.1 |
| `+5V` | K1.JD-VCC, A3.VCC, J3.red, U1.OUT+, TP2.1, TVS2.K, D2.A |
| `+5V_ESP` | A1.VIN, D2.K, C2.+, C3.1 |
| `+3V3` | A1.3V3, A2.3.3V, C5.+, C6.1, K1.VCC, A4.VCC, TP3.1 |
| `GND` | A1.GND, A2.GND, C5.-, C6.2, D7.K, D8.K, K1.GND, SV1.2, D4.A, A3.GND, M1.2, D3.A, R2.2, R4.2, C7.2, J3.black, A4.GND, J1.-, TVS1.A, C1.-, U1.IN-, U1.OUT-, C8.2, TVS2.A, C2.-, C3.2, TP4.1 |
| `ACS_OUT` | A3.OUT, R1.2 |
| `ACS_SENSE` | A1.IO35, R1.1, R2.1 |
| `FLOW_SENSE` | A1.IO34, R3.1, R4.1, C7.1 |
| `FLOW_SIG` | R3.2, J3.yellow |
| `I2C_SCL` | A1.IO22, A4.SCL |
| `I2C_SDA` | A1.IO21, A4.SDA |
| `LED_PUMP` | A1.IO16, R8.1 |
| `LED_PUMP_A` | R8.2, D8.A |
| `LED_RX` | A1.IO17, R7.1 |
| `LED_RX_A` | R7.2, D7.A |
| `LORA_DIO0` | A1.IO4, A2.DIO0 |
| `LORA_MISO` | A1.IO19, A2.MISO |
| `LORA_MOSI` | A1.IO23, A2.MOSI |
| `LORA_NSS` | A1.IO5, A2.NSS |
| `LORA_RST` | A1.IO14, A2.RST |
| `LORA_SCK` | A1.IO18, A2.SCK |
| `PUMP_P` | A3.IP-, M1.1, D3.K |
| `PUMP_RELAY_OUT` | K1.NO1, A3.IP+ |
| `RELAY_PUMP` | A1.IO25, K1.IN1 |
| `RELAY_VALVE` | A1.IO26, K1.IN2 |
| `RF_ANT` | A2.ANT, ANT1.1 |
| `VALVE_P` | K1.NO2, SV1.1, D4.K |
| not connected | A1.IO27, K1.NC1, K1.NC2 |

### Parts

| Ref | Part | Value / rating | Qty |
|---|---|---|---|
| K1 | 2-channel relay module | opto-isolated, active-LOW, 5 V coils | 1 |
| A3 | ACS712-30A | 66 mV/A, zero at VCC/2 | 1 |
| A1 | ESP32 DevKit V1 | ESP32-WROOM-32, 30-pin, 2 x 15 headers | 1 |
| A4 | INA219 module | I2C 0x40, bus voltage only | 1 |
| A2 | LoRa SX1278 Ra-02 | Ai-Thinker Ra-02, 433 MHz, 3.3 V only | 1 |
| J1 | Battery | 12 V, 2-pole, 10 A | 1 |
| J3 | Flow meter | YF-S201, 3-pole | 1 |
| U1 | Buck 12 V -> 5 V | LM2596 module, set 5.10 V (rec.) | 1 |
| S1 | Emergency stop, latching, NC (panel) | E-stop NC | 1 |
| F1 | Fuse with holder | 7.5 A slow | 1 |
| D4, D3 | Rectifier diode 1 A 1000 V (flyback) | 1N4007 | 2 |
| D2 | Schottky diode 40 V 1 A (USB back-feed) | SS14 (rec.) | 1 |
| D1 | Schottky diode 40 V 3 A (buck feed) | SS34 (rec.) | 1 |
| TVS1 | TVS diode 15 V 600 W | SMBJ15A (rec.) | 1 |
| TVS2 | TVS diode 5 V 600 W | SMBJ5.0A (rec.) | 1 |
| M1 | DC pump 12 V | 12 V 3.5 A | 1 |
| SV1 | Solenoid valve 12 V | 12 V valve | 1 |
| C6, C8, C3 | Capacitor, ceramic X7R | 100 nF (rec.) | 3 |
| C7 | Capacitor, ceramic X7R | 100 nF | 1 |
| C1 | Capacitor, electrolytic | 470 uF 25 V (rec.) | 1 |
| C2 | Capacitor, electrolytic | 100 uF 10 V (rec.) | 1 |
| C5 | Capacitor, electrolytic | 100 uF 10 V | 1 |
| R1 | Resistor | 10 k 1% (rec.) | 1 |
| R2 | Resistor | 12 k 1% (rec.) | 1 |
| R3 | Resistor | 6.8 k 1% (rec.) | 1 |
| R4 | Resistor | 11 k 1% (rec.) | 1 |
| R7, R8 | Resistor | 220 R (rec.) | 2 |
| D7 | LED 5 mm | radio RX | 1 |
| D8 | LED 5 mm | pump ON | 1 |
| ANT1 | Antenna 433 MHz | quarter-wave, SMA, with u.FL-SMA pigtail | 1 |
| TP1, TP2, TP3, TP4 | Test point | loop / pad | 4 |

## PCB layout guidance

* **Ground.** One star point per board at the buck output negative. On a two-layer board, a solid ground pour on the bottom layer with the high-current returns (Node C pump and valve) routed on their own wide traces to the star point, not through the pour under the ESP32 and the analog dividers.
* **Current.** Node C: size the 12 V pump path for the 7.5 A fuse: about 5 mm on 1 oz outer copper for a 10 C rise (IPC-2221), or 2 oz copper, or wire. Node A and Node B 12 V paths carry under 1 A.
* **RF.** Keep the ESP32 module's antenna at the board edge with no copper on any layer under it. Mount the Ra-02 near an edge with the u.FL pigtail running straight to a bulkhead SMA; never power a radio without its antenna.
* **Decoupling.** Each capacitor on the sheets sits at the pin it names, with short traces to ground.
* **Analog.** Node C divider resistors and C7 close to GPIO 34 / 35; keep relay and pump traces away from them.
* **Isolation.** Node C relay contacts and the 12 V load wiring on one side of the board, logic on the other.
* **Mechanical.** Screw terminals for every field wire (battery, probe, pump, valve, flow meter); locking headers for the panel harnesses; conformal coating for the field boxes, masking connectors, the SD slot, the BMP280 opening and the RF sockets.

## Checks

`python -I tools/gen_reference_circuits.py --check` runs these on every sheet (also in the host tests):

* ESP32 pin numbers come from the node's `pins.h`, and every `*_PIN` macro there appears on the sheet.
* Every pin is connected (or explicitly marked NC), no pin sits on two nets, every net has two or more pins.
* No net joins an output that can reach 5 V to a 3.3 V-only pin; no logic pin is tied to a rail.
* Every supply pin sits on a rail whose designed band is inside the pin's rated range (for example the MAX485 on +5V, 4.95-5.25 V, inside its 4.75-5.25 V).
* Drawing: no dangling wire end, no wire touching a pin or wire of another net, no pin without a wire or label.

Result of the last run:

| Sheet | Parts | Nets | Errors |
|---|---|---|---|
| RC-00 | - | - | 0 |
| RC-01 | 33 | 31 | 0 |
| RC-02 | 42 | 36 | 0 |
| RC-03 | 3 | 17 | 0 |
| RC-04 | 38 | 30 | 0 |
