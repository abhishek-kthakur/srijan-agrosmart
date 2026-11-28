"""
hmi_diag.py - white-screen diagnosis for the 3.5" display on the Pico 2 W.

Run it from Thonny (press Stop first). It needs lcd.py on the Pico. Every step prints a verdict;
the screen also changes colour, so the result can be read from the display too.

  1. Pico and firmware          what is running
  2. Short test                 are two display lines touching each other?
  3. Controller ID              does the display answer? (0x9486 expected)
  4. Fill with the fast bus     screen RED, GREEN, BLUE   (the HMI's normal bus)
  5. Fill with the plain bus    screen RED, GREEN, BLUE   (slow, simplest bus)

Copy everything this prints and send it.
"""

import os
import sys
import time
from machine import Pin

LINES = {"RST": 12, "CS": 13, "RS": 26, "WR": 11, "RD": 10,
         "D0": 0, "D1": 27, "D2": 2, "D3": 3, "D4": 4, "D5": 5, "D6": 6, "D7": 28}


def step(n, text):
    print("\n[%d] %s" % (n, text))


def short_test():
    """Each line driven low in turn while all the others are pulled up: a neighbour that also
    reads low is touching it. Open (broken) wires can not be seen this way, only shorts."""
    pins = {name: Pin(gp, Pin.IN, Pin.PULL_UP) for name, gp in LINES.items()}
    time.sleep_ms(5)
    stuck = [name for name, p in pins.items() if p.value() == 0]
    if stuck:
        print("    held LOW with nothing driving it (short to GND?):", ", ".join(stuck))
    shorts = []
    for name, gp in LINES.items():
        drv = Pin(gp, Pin.OUT, value=0)
        time.sleep_us(50)
        for other, p in pins.items():
            if other != name and other not in stuck and p.value() == 0:
                pair = tuple(sorted((name, other)))
                if pair not in shorts:
                    shorts.append(pair)
        drv.init(Pin.IN, Pin.PULL_UP)
    if shorts:
        for a, b in shorts:
            print("    SHORT: %s (GP%d) touches %s (GP%d)" % (a, LINES[a], b, LINES[b]))
    if not stuck and not shorts:
        print("    OK: no two display lines touch each other")
    return not stuck and not shorts


def fills(d, label):
    for name, colour in (("RED", 0xF800), ("GREEN", 0x07E0), ("BLUE", 0x001F)):
        d.fill_rect(0, 0, d.width, d.height, colour)
        print("    %s bus: screen should now be %s" % (label, name))
        time.sleep(2)


def main():
    step(1, "Pico and firmware")
    print("    " + os.uname().machine + " | MicroPython " + os.uname().release)
    if "RP2350" not in os.uname().machine:
        print("    NOTE: not an RP2350 board: lcd.py uses RP2040 register addresses then")

    step(2, "Short test on the 13 display lines")
    short_test()

    step(3, "Controller ID")
    import lcd  # noqa: E402  (after the short test: lcd takes the pins over)
    d = lcd.LCD()
    ident = d.id
    if ident in (0x9486, 0x9488, 0x9481):
        print("    OK: display answers, ID 0x%04X" % ident)
    elif ident in (0x0000, 0xFFFF):
        print("    NO ANSWER (ID 0x%04X): check RD (GP10), CS (GP13), RS (GP26), RST (GP12), GND, 5 V" % ident)
    else:
        print("    ODD ID 0x%04X: one data line D0-D7 is wrong or loose" % ident)

    step(4, "Fill using the HMI's normal bus (%s)" % lcd.BUS)
    fills(d, lcd.BUS)

    step(5, "Fill using the plain-Python bus")
    lcd._write, lcd._fill = lcd._py_write, lcd._py_fill
    d.init(d.variant)
    fills(d, "python")

    print("\nDONE. Which colours did the screen show in step 4 and in step 5?")


try:
    main()
except Exception as e:
    print("\nERROR:")
    sys.print_exception(e)
