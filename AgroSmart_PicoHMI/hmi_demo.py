"""
hmi_demo.py - the complete Node B HMI on a bare Pico 2 W + 3.5" display, fed by a simulated Node B.

Use it to evaluate the HMI before it is connected to Node B: no ESP32, no UART wire. Everything else
is the real code - frame parser, model, screens, touch, buttons. The screen shows DEMO in the top
left the whole time; tap DEMO to jump to the next scene (normal, irrigating, settling, rain lock,
Node C lost, faults). IRRIGATE NOW, EMERGENCY STOP and RELOAD act on the simulated Node B, and the
console shows what it received.

Run from Thonny with every AgroSmart_PicoHMI .py file copied to the Pico (Stop first if main.py is
already running).
"""

import lcd
import touch
import pilink
import hmi_app
import hmi_sim

display = lcd.LCD()
panel = touch.Touch(display)
sim = hmi_sim.Simulator(hmi_app.now_ms())
link = pilink.PiLink(uart=hmi_sim.SimUart(sim, hmi_app.now_ms))
print("HMI demo: simulated Node B. Tap DEMO (top left) for the next scene.")
hmi_app.run(display, panel, link, demo=sim)
