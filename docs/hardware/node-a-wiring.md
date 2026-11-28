# Node A - hardware wiring (ESP32-WROOM-32)

Node A is the field sensor node: RS-485 soil probe, GPS, LoRa uplink and four status LEDs. This page is the
wiring side of `AgroSmart_NodeA/pins.h`; `tests/test_pin_map_nodes.py` fails if the two disagree.

## 1. Final pin map

| ESP32 GPIO | Signal | Connects to | Note |
|---|---|---|---|
| **18** | LoRa SCK | SX1278 SCK | VSPI native pin |
| **19** | LoRa MISO | SX1278 MISO | VSPI native pin |
| **23** | LoRa MOSI | SX1278 MOSI | VSPI native pin |
| **5** | LoRa NSS | SX1278 NSS | VSPI native chip select |
| **14** | LoRa RST | SX1278 RST | plain output |
| **2** | LoRa DIO0 | SX1278 DIO0 | **known exception, see section 3** |
| **4** | RS-485 DE and RE | transceiver DE + RE (tied together) | high = transmit, low = receive |
| **16** (RX2) | RS-485 RX | transceiver RO | UART2 default pin |
| **17** (TX2) | RS-485 TX | transceiver DI | UART2 default pin |
| **32** | GPS RX | GPS module **TX** | input; module TX goes to this pin |
| **13** | GPS TX | GPS module RX | optional (only used to configure the module) |
| **25** | LED white | LED + resistor | |
| **26** | LED green | LED + resistor | |
| **27** | LED yellow | LED + resistor | |
| **33** | LED red | LED + resistor | |

Never used: **0, 12, 15** (boot-strapping), **6-11** (flash), **1, 3** (USB serial), **34-39** (input-only, free).
15 GPIOs are used in total.

## 2. Wiring rules

* **Common ground.** The ESP32, the RS-485 transceiver, the GPS module and the LoRa module must share one ground.
  The soil probe's power return joins the same ground.
* **Soil probe power.** Industrial RS-485 probes normally need more than the ESP32's 3.3 V pin can supply
  (check the probe's datasheet for its supply range and current). Power it from its own supply, never from
  the ESP32 3.3 V pin, and share only the ground.
* **RS-485 direction pin.** The firmware drives one pin (GPIO 4) for both driver-enable and receiver-enable,
  so the transceiver's DE and RE inputs must be joined. A module with automatic direction control does not
  need GPIO 4 connected, but the firmware still drives it, so leave it free.
* **RS-485 line.** A to A, B to B. Add a 120 ohm terminator across A and B at the far end of a long cable.
* **GPS.** Cross the data lines: the module's TX goes to GPIO 32, the module's RX (optional) to GPIO 13.
  Give the GPS a clear view of the sky; the first fix can take minutes.
* **LoRa module.** 3.3 V only (never 5 V). Keep the supply wires short and add a 100 uF capacitor close
  to the module: transmit bursts pull enough current to reset a weak supply. Always connect the antenna
  before powering on; transmitting without one can damage the radio.
* **LEDs.** One series resistor per LED, 220 to 470 ohm, from the GPIO through the LED to ground.

## 3. Known exception: LoRa DIO0 on GPIO 2

GPIO 2 is a boot-strapping pin: it must be low or floating while the chip starts. The SX1278 DIO0 output
idles low, so this normally works, but it is the one pin choice on Node A that can interfere with
flashing or booting if the module ever drives it high at reset. `tests/test_pin_map_nodes.py` allows it
only as a named exception. The clean fix is to move DIO0 to a free input-only pin such as **GPIO 35**
(and change `LORA_DIO0_PIN` in `pins.h` to match); do this only together with the physical re-wire.

## 4. Before first power

1. Check continuity: every pin in section 1 reaches only its module pin (no two pins shorted).
2. Check the LoRa supply is 3.3 V with the antenna fitted.
3. Check the probe's supply voltage against its datasheet before connecting it to the RS-485 module.
4. Flash `AgroSmart_NodeA` and open the serial monitor at 115200 baud. The RS-485 start-up line must read
   `RS-485 UART2  RX=16 TX=17 DE=4`; paste the rest of the start-up output if anything else looks wrong.

## 5. Parts to confirm on the bench

The firmware does not say which RS-485 transceiver module, GPS module or probe model is fitted. Note them here
once confirmed (supply voltage, current, whether DE and RE are joined, whether the module has automatic direction).
