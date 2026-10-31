"""
main.py - AgroSmart Node B operator display: Pico 2 W + 3.5" parallel TFT with resistive touch.
Runs at boot.

    Node B link   UART1 115200 baud: Pico GP8 (TX, pin 11) -> ESP32 GPIO16 (RX2)
                                     Pico GP9 (RX, pin 12) <- ESP32 GPIO17 (TX2)
    Display       lcd.py      Touch  touch.py      Screens  hmi_ui.py      Data  hmi_model.py

To evaluate the screens without Node B, run hmi_demo.py instead.
If the HMI ever stops on an error it shows the error, waits RESTART_S and restarts the Pico.
"""

import time
import machine
import lcd
import touch
import pilink
import hmi_app

RESTART_S = 10

display = lcd.LCD()
try:
    panel = touch.Touch(display)
    link = pilink.PiLink()
    print("HMI ready: waiting for Node B on UART1 (GP8 TX, GP9 RX) at 115200")
    hmi_app.run(display, panel, link)
except Exception as e:
    import sys

    sys.print_exception(e)
    display.fill_rect(0, 0, display.width, display.height, 0)
    display.text("HMI ERROR - restarting", 8, 8, 0xF800, 0, 2)
    display.text(str(e)[:58], 8, 40, 0xFFFF, 0, 1)
    time.sleep(RESTART_S)
    machine.reset()
