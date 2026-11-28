# AgroSmart Node B operator display (Pico 2 W + 3.5" touch display)

The Pi Pico 2 W drives a 3.5" MCUFRIEND-style parallel TFT (ILI9486, 480 x 320, resistive touch) and
shows everything Node B knows about itself, Node A (field sensor) and Node C (pump). It sends three
operator commands back to Node B: IRRIGATE NOW, EMERGENCY STOP and STATUS REQUEST.

## Files

| File | What it is |
|---|---|
| `main.py` | Production: the HMI on the real Node B link. Runs at boot. |
| `hmi_demo.py` | Evaluation: the complete HMI fed by a simulated Node B, no ESP32 needed. |
| `hmi_app.py` | Main loop shared by both (link, touch, redraw). |
| `hmi_ui.py` | The six screens, buttons and drawing cache. No hardware imports. |
| `hmi_model.py` | Turns Node B's frames into what the screens show (states, ages, alarms). No hardware imports. |
| `hmi_sim.py` | The simulated Node B used by `hmi_demo.py`. |
| `pilink.py` | Frame parser and command sender for the Node B UART link. |
| `confirm.py` | Two-tap confirmation for IRRIGATE NOW. |
| `lcd.py`, `lcd_fast.py` | Display driver; `lcd_fast.py` holds the two fast bus loops (MicroPython viper). |
| `touch.py` | Touch panel on the shared display lines, with this panel's calibration. |
| `bringup/parallel_tft_check.py` | Display-only wiring test (colours, text, controller ID). |
| `bringup/touch_check.py` | Touch wiring test, plate scan and calibration (prints the CAL line for `touch.py`). |

## Wiring

| Shield / signal | Pico 2 W | Pin |
|---|---|---|
| LCD_RST | GP12 | 16 |
| LCD_CS | GP13 | 17 |
| LCD_RS (also touch plate A) | GP26 | 31 |
| LCD_WR (also touch plate B) | GP11 | 15 |
| LCD_RD | GP10 | 14 |
| LCD_D0 | GP0 | 1 |
| LCD_D1 | GP27 | 32 |
| LCD_D2 .. D5 | GP2 .. GP5 | 4, 5, 6, 7 |
| LCD_D6 (also touch plate A) | GP6 | 9 |
| LCD_D7 (also touch plate B) | GP28 | 34 |
| Node B link: Pico TX to ESP32 GPIO 16 (RX2) | GP8 (UART1 TX) | 11 |
| Node B link: Pico RX from ESP32 GPIO 17 (TX2) | GP9 (UART1 RX) | 12 |
| GND (display, ESP32) | GND | 38 |
| Pico power | VSYS from the 5 V rail through a Schottky diode | 39 |
| Display 5V | the Node B 5 V rail (on the bench: VBUS, pin 40) | - |

Never use GP23, GP24, GP25 or GP29 (the Pico 2 W's Wi-Fi chip). Free: GP1, GP7, GP14 to GP22.
The touch plates found on this shield are LCD_RS + LCD_D6 and LCD_WR + LCD_D7; each needs one line on
an analog pin, which is why RS and D7 sit on GP26 and GP28.

## Running it

1. Copy every `.py` file of this folder (not `tests/`) to the Pico with Thonny.
2. **Evaluate first:** open `hmi_demo.py` in Thonny and Run (press Stop first if `main.py` is running).
   The screen shows **DEMO** at the top left; tap it to step through the scenes: all normal,
   irrigating, settling, rain lock, Node C lost, faults. The buttons act on the simulated Node B and
   the console shows what it received.
3. **In Node B:** wire GP8 / GP9 / GND to the ESP32 and reset the Pico; `main.py` starts by itself and
   shows NO LINK until the first health frame arrives (every 60 s in production firmware).

If the screen shows garbage with the fast bus, set `FAST = False` in `lcd.py` (plain-Python bus,
slower redraws). If touch is offset, run `bringup/touch_check.py` and paste its `CAL = (...)` line into
`touch.py`.

## Screens

Top bar on every page: node chips A / B / C (green ok, yellow warning, red fault, grey unknown),
link state or the last message, and a red **STOP** button (one tap, no confirmation).

| Tab | Shows |
|---|---|
| HOME | one card per node, the irrigation decision, the two most severe alarms |
| SOIL (Node A) | soil moisture against wilting point / irrigation start / field capacity, soil temperature, EC, pH, N-P-K, GPS, link age and RSSI |
| PUMP (Node C) | pump state, battery and the battery gate, link, irrigation status, dose and reason; IRRIGATE NOW (tap twice within 4 s) and EMERGENCY STOP |
| AIR (Node B) | air temperature, humidity, pressure, rain over 24 h, VPD, rain lock and rainfall against its limit |
| SYS (Node B) | firmware, uptime, reboots, memory, SD card, WiFi, bus and task status, link frame counters |
| FARM | the active farm profile; RELOAD asks Node B to send it again |

A value Node B has not sent (or sent as NaN, such as humidity without a humidity sensor) shows `--`.

## Tests on a PC

    python -I AgroSmart_PicoHMI/tests/test_hmi.py      # model, simulator, parser, screens, buttons
    python -I tools/render_hmi_screens.py               # the documented screens as PNG in docs/hmi/ (--all: every page)
