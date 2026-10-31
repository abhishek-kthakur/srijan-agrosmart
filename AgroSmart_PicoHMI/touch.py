"""
touch.py - the 4-wire resistive touch panel of the 3.5" shield, read through the display lines.

On this shield the two resistive plates sit on display lines (found by bringup/touch_check.py):
    plate A = LCD_RS (GP26, analog) + LCD_D6 (GP6)
    plate B = LCD_D7 (GP28, analog) + LCD_WR (GP11)
Every measurement borrows those lines from the display and hands them back with lcd.restore_bus().

CAL is this panel's calibration in landscape (rotation 1), from bringup/touch_check.py. Re-run that
script and paste its CAL line here if the panel or the rotation changes.
"""

import time
from machine import Pin, ADC

PLATE_A = (26, 6)  # (analog pin, other pin)
PLATE_B = (28, 11)
CAL = (1, 3455, 675, 823, 3259, 480, 320, 30)

SAMPLES = 7  # ADC readings per axis, median taken
SETTLE_US = 100  # wait after switching the plates before measuring
Z_MAX = 3900  # contact reading above this = too light a touch to trust
AGREE = 60  # two readings in a row must agree within this many raw counts


def apply_cal(cal, raw_a, raw_b):
    swap, x0, x1, y0, y1, w, h, m = cal
    rx, ry = (raw_b, raw_a) if swap else (raw_a, raw_b)
    x = m + (rx - x0) * (w - 2 * m) // (x1 - x0)
    y = m + (ry - y0) * (h - 2 * m) // (y1 - y0)
    return max(0, min(w - 1, x)), max(0, min(h - 1, y))


class Touch:
    def __init__(self, lcd, cal=CAL):
        self.lcd = lcd
        self.cal = cal
        self.a_adc, self.a_dig = PLATE_A
        self.b_adc, self.b_dig = PLATE_B
        self._prev = None

    def _adc(self, n):
        time.sleep_us(SETTLE_US)
        adc = ADC(Pin(n))
        vals = sorted(adc.read_u16() >> 4 for _ in range(SAMPLES))  # 12 bit
        return vals[len(vals) // 2]

    def _pressed(self):
        Pin(self.a_adc, Pin.OUT, None, value=0)
        Pin(self.a_dig, Pin.OUT, None, value=0)
        Pin(self.b_adc, Pin.IN, None)
        sense = Pin(self.b_dig, Pin.IN, Pin.PULL_UP)
        time.sleep_us(SETTLE_US)
        return sense.value() == 0

    def raw(self):
        """(raw_a, raw_b, z) of the current touch, or None."""
        try:
            if not self._pressed():
                return None
            Pin(self.a_adc, Pin.OUT, None, value=1)
            Pin(self.a_dig, Pin.OUT, None, value=0)
            Pin(self.b_dig, Pin.IN, None)
            raw_a = self._adc(self.b_adc)
            Pin(self.b_adc, Pin.OUT, None, value=1)
            Pin(self.b_dig, Pin.OUT, None, value=0)
            Pin(self.a_dig, Pin.IN, None)
            raw_b = self._adc(self.a_adc)
            Pin(self.a_dig, Pin.OUT, None, value=0)
            Pin(self.b_dig, Pin.OUT, None, value=1)
            ADC(Pin(self.b_adc))
            z1 = self._adc(self.a_adc)
            z2 = self._adc(self.b_adc)
            if not self._pressed():
                return None
            return raw_a, raw_b, max(0, z2 - z1)
        finally:
            self.lcd.restore_bus()

    def point(self):
        """Screen (x, y) of a firm, steady touch, or None. Two readings in a row must agree."""
        r = self.raw()
        if r is None or r[2] > Z_MAX:
            self._prev = None
            return None
        prev, self._prev = self._prev, r
        if prev is None or abs(r[0] - prev[0]) > AGREE or abs(r[1] - prev[1]) > AGREE:
            return None
        return apply_cal(self.cal, r[0], r[1])
