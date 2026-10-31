"""
Touch check - Pico 2 W (MicroPython). 3.5" MCUFRIEND-style parallel TFT with 4-wire resistive touch.

Same wiring as parallel_tft_check.py (nothing to rewire):

    LCD_RST  GP12      LCD_D0  GP0       LCD_D4  GP4       5V   -> VBUS (pin 40)
    LCD_CS   GP13      LCD_D1  GP27      LCD_D5  GP5       GND  -> GND
    LCD_RS   GP26      LCD_D2  GP2       LCD_D6  GP6
    LCD_WR   GP11      LCD_D3  GP3       LCD_D7  GP28
    LCD_RD   GP10

The touch panel shares display lines. Each of its two resistive plates joins two of the lines
LCD_WR, LCD_RS, LCD_CS, LCD_D0, LCD_D1, LCD_D6, LCD_D7 (which two depends on the shield). The plate
scan finds them. To be measured, each plate needs one line on an analog-capable Pico pin (GP26, GP27
or GP28); if one does not, the scan says which single wire to move. On this shield the scan found
LCD_RS - LCD_D6 and LCD_WR - LCD_D7, so LCD_D7 sits on GP28 and LCD_RS on GP26.

What it does (run it from Thonny, do NOT touch the screen while it starts)
  1. Starts the display (controller type taken from its ID register).
  2. Plate scan: finds which lines are joined by the two touch plates and prints them.
  3. Calibration: press each of the three red + marks (top-left, top-right, bottom-right) firmly
     with a stylus or fingernail and keep still until the mark turns GREEN, then lift. A mark only
     takes a reading from a fresh, steady, firm press. Axis swap and direction are found
     automatically and the result is checked for consistency. It is printed as CAL = (...): send it
     to me, the HMI will use it. Paste it into CAL below to skip the calibration next time.
  4. Drawing test: touch anywhere and a dot appears under the touch point; position, raw readings
     and z (contact voltage: lower = firmer press) are printed and shown at the bottom. Touch the
     CLEAR box (top right) to clear.
"""

import os
import time
import framebuf
from array import array
from machine import Pin, ADC, mem32

# ============================================================================
#  Settings
# ============================================================================
LCD_RST = 12
LCD_CS = 13
LCD_RS = 26
LCD_WR = 11
LCD_RD = 10
DATA_PINS = (0, 27, 2, 3, 4, 5, 6, 28)  # GP number of LCD_D0 .. LCD_D7

VARIANT_FALLBACK = "9486"  # used if the ID register is not recognised
ROTATION = 1  # 1 = landscape 480 x 320 (same as the display test)
INVERT = False
SWAP_RB = False

# Lines that can carry the touch plates on these shields, and the Pico's analog-capable pins.
TOUCH_LINES = {LCD_WR: "LCD_WR", LCD_RS: "LCD_RS", LCD_CS: "LCD_CS", DATA_PINS[0]: "LCD_D0",
               DATA_PINS[1]: "LCD_D1", DATA_PINS[6]: "LCD_D6", DATA_PINS[7]: "LCD_D7"}
ADC_PINS = (26, 27, 28)

CAL = None  # paste the printed CAL tuple here to skip calibration
SAMPLES = 7  # ADC readings per axis (median taken)
SETTLE_US = 100  # wait after switching the plates before measuring
MIN_SPAN = 300  # raw counts between calibration marks; less means a bad calibration touch
MARGIN = 30  # distance of the calibration marks from the screen edge, in pixels
Z_MAX = 3900  # contact reading (0..4095) above this = too light a touch, ignored
STABLE_SPAN = 80  # calibration: all readings of the hold window within this many counts
CAL_SKEW = 0.25  # calibration: cross-axis change allowed, as a fraction of the main change

BLACK = 0x0000
WHITE = 0xFFFF
RED = 0xF800
GREEN = 0x07E0
BLUE = 0x001F
YELLOW = 0xFFE0
CYAN = 0x07FF
GREY = 0x8410

# ============================================================================
#  Display driver (same as parallel_tft_check.py)
# ============================================================================
SIO_BASE = 0xD0000000
if "RP2350" in os.uname().machine:
    _SET_OFF, _CLR_OFF = 0x018, 0x020
else:
    _SET_OFF, _CLR_OFF = 0x014, 0x018
A_IN = SIO_BASE + 0x004
A_SET = SIO_BASE + _SET_OFF
A_CLR = SIO_BASE + _CLR_OFF
WRM = 1 << LCD_WR
DMASK = 0
for _p in DATA_PINS:
    DMASK |= 1 << _p
LUT = array("I", [0] * 256)  # byte -> mask of the data pins that must be high
for _v in range(256):
    _m = 0
    for _bit in range(8):
        if _v & (1 << _bit):
            _m |= 1 << DATA_PINS[_bit]
    LUT[_v] = _m


class Tft:
    def __init__(self):
        self.rst = Pin(LCD_RST, Pin.OUT, value=1)
        self.cs = Pin(LCD_CS, Pin.OUT, value=1)
        self.rs = Pin(LCD_RS, Pin.OUT, value=1)
        self.wr = Pin(LCD_WR, Pin.OUT, value=1)
        self.rd = Pin(LCD_RD, Pin.OUT, value=1)
        self.data = [Pin(p, Pin.OUT, value=0) for p in DATA_PINS]
        self.width, self.height = 320, 480

    def restore_bus(self):
        """Give every shared line back to the display after a touch measurement."""
        self.rs.init(Pin.OUT, pull=None, value=1)
        self.cs.init(Pin.OUT, pull=None, value=1)
        self.wr.init(Pin.OUT, pull=None, value=1)
        for p in self.data:
            p.init(Pin.OUT, pull=None, value=0)

    def _put(self, b):
        mem32[A_CLR] = DMASK | WRM  # WR low, data low
        mem32[A_SET] = LUT[b]  # data on the bus
        mem32[A_SET] = WRM  # WR high: the controller latches the byte

    def _command(self, c):  # CS must already be low
        self.rs(0)
        self._put(c)
        self.rs(1)

    def _data(self, seq):
        for b in seq:
            self._put(b)

    def cmd(self, c, data=()):
        self.cs(0)
        self._command(c)
        self._data(data)
        self.cs(1)

    def hw_reset(self):
        self.rst(1)
        time.sleep_ms(5)
        self.rst(0)
        time.sleep_ms(20)
        self.rst(1)
        time.sleep_ms(150)

    def read_id(self):
        self.cs(0)
        self._command(0xD3)
        for p in self.data:
            p.init(Pin.IN)
        vals = []
        for _ in range(4):  # dummy, 0x00, high byte, low byte
            self.rd(0)
            time.sleep_us(5)
            raw = mem32[A_IN]
            v = 0
            for i in range(8):
                v |= ((raw >> DATA_PINS[i]) & 1) << i
            vals.append(v)
            self.rd(1)
            time.sleep_us(5)
        for p in self.data:
            p.init(Pin.OUT, value=0)
        self.cs(1)
        return (vals[2] << 8) | vals[3]

    def init(self, name):
        self.hw_reset()
        self.cmd(0x01)  # software reset
        time.sleep_ms(150)
        self.cmd(0x11)  # sleep out
        time.sleep_ms(150)
        if name == "9486":
            self.cmd(0x3A, b"\x55")
            self.cmd(0xC2, b"\x44")
            self.cmd(0xC5, b"\x00\x00\x00\x00")
            self.cmd(0xE0, bytes((0x0F, 0x1F, 0x1C, 0x0C, 0x0F, 0x08, 0x48, 0x98,
                                  0x37, 0x0A, 0x13, 0x04, 0x11, 0x0D, 0x00)))
            self.cmd(0xE1, bytes((0x0F, 0x32, 0x2E, 0x0B, 0x0D, 0x05, 0x47, 0x75,
                                  0x37, 0x06, 0x10, 0x03, 0x24, 0x20, 0x00)))
        elif name == "9488":
            self.cmd(0xE0, bytes((0x00, 0x03, 0x09, 0x08, 0x16, 0x0A, 0x3F, 0x78,
                                  0x4C, 0x09, 0x0A, 0x08, 0x16, 0x1A, 0x0F)))
            self.cmd(0xE1, bytes((0x00, 0x16, 0x19, 0x03, 0x0F, 0x05, 0x32, 0x45,
                                  0x46, 0x04, 0x0E, 0x0D, 0x35, 0x37, 0x0F)))
            self.cmd(0xC0, b"\x17\x15")
            self.cmd(0xC1, b"\x41")
            self.cmd(0xC5, b"\x00\x12\x80")
            self.cmd(0x3A, b"\x55")
            self.cmd(0xB1, b"\xA0")
            self.cmd(0xB4, b"\x02")
            self.cmd(0xB6, b"\x02\x02")
        elif name == "9481":
            self.cmd(0xB0, b"\x00")
            self.cmd(0xD0, b"\x07\x42\x18")
            self.cmd(0xD1, b"\x00\x07\x10")
            self.cmd(0xD2, b"\x01\x02")
            self.cmd(0xC0, b"\x10\x3B\x00\x02\x11")
            self.cmd(0xC5, b"\x03")
            self.cmd(0xC8, bytes((0x00, 0x32, 0x36, 0x45, 0x06, 0x16, 0x37, 0x75,
                                  0x77, 0x54, 0x0C, 0x00)))
            self.cmd(0x3A, b"\x55")
        else:
            self.cmd(0x3A, b"\x55")
        self.cmd(0x21 if INVERT else 0x20)
        mad = (0x48, 0x28, 0x88, 0xE8)[ROTATION & 3]
        if SWAP_RB:
            mad ^= 0x08
        self.cmd(0x36, bytes((mad,)))
        self.width, self.height = (480, 320) if ROTATION & 1 else (320, 480)
        self.cmd(0x29)  # display on
        time.sleep_ms(50)

    def _window(self, x0, y0, x1, y1):  # CS must already be low
        self._command(0x2A)
        self._data((x0 >> 8, x0 & 0xFF, x1 >> 8, x1 & 0xFF))
        self._command(0x2B)
        self._data((y0 >> 8, y0 & 0xFF, y1 >> 8, y1 & 0xFF))
        self._command(0x2C)

    def fill_rect(self, x, y, w, h, color):
        if x < 0:
            w += x
            x = 0
        if y < 0:
            h += y
            y = 0
        if x + w > self.width:
            w = self.width - x
        if y + h > self.height:
            h = self.height - y
        if w <= 0 or h <= 0:
            return
        self.cs(0)
        self._window(x, y, x + w - 1, y + h - 1)
        hi = LUT[color >> 8]
        lo = LUT[color & 0xFF]
        mask = DMASK | WRM
        m = mem32
        clr = A_CLR
        st = A_SET
        for _ in range(w * h):
            m[clr] = mask
            m[st] = hi
            m[st] = WRM
            m[clr] = mask
            m[st] = lo
            m[st] = WRM
        self.cs(1)

    def text(self, s, x, y, fg=WHITE, bg=BLACK, size=1):
        w = 8 * len(s)
        buf = bytearray(w)
        fb = framebuf.FrameBuffer(buf, w, 8, framebuf.MONO_HLSB)
        fb.fill(0)
        fb.text(s, 0, 0, 1)
        fgb = bytes((fg >> 8, fg & 0xFF)) * size
        bgb = bytes((bg >> 8, bg & 0xFF)) * size
        if x + w * size > self.width or y + 8 * size > self.height:
            return
        self.cs(0)
        self._window(x, y, x + w * size - 1, y + 8 * size - 1)
        for row in range(8):
            line = bytearray()
            for col in range(w):
                line += fgb if fb.pixel(col, row) else bgb
            for _ in range(size):
                self._data(line)
        self.cs(1)


# ============================================================================
#  Resistive touch on the shared lines
# ============================================================================
class Touch:
    def __init__(self, tft, plate_a, plate_b):
        """plate_a, plate_b: (analog pin, other pin) of each plate, from find_plates()."""
        self.tft = tft
        self.a_adc, self.a_dig = plate_a
        self.b_adc, self.b_dig = plate_b

    def _adc(self, n):
        time.sleep_us(SETTLE_US)
        adc = ADC(Pin(n))
        vals = sorted(adc.read_u16() >> 4 for _ in range(SAMPLES))  # 12-bit, 0..4095
        return vals[len(vals) // 2]

    def _pressed(self):
        """Both pins of plate A low, plate B pulled up: a touch joins the plates and pulls B low."""
        Pin(self.a_adc, Pin.OUT, None, value=0)
        Pin(self.a_dig, Pin.OUT, None, value=0)
        Pin(self.b_adc, Pin.IN, None)
        sense = Pin(self.b_dig, Pin.IN, Pin.PULL_UP)
        time.sleep_us(SETTLE_US)
        return sense.value() == 0

    def is_pressed(self):
        try:
            return self._pressed()
        finally:
            self.tft.restore_bus()

    def sample(self):
        """(raw_a, raw_b, z) of the current touch, or None if the screen is not touched.

        z is the voltage across the contact between the plates (0..4095): small for a firm press,
        close to 4095 for a barely-touching one, whose position readings are not reliable."""
        try:
            if not self._pressed():
                return None
            # position along plate A: drive A end to end, measure it through plate B
            Pin(self.a_adc, Pin.OUT, None, value=1)
            Pin(self.a_dig, Pin.OUT, None, value=0)
            Pin(self.b_dig, Pin.IN, None)
            raw_a = self._adc(self.b_adc)
            # position along plate B: drive B end to end, measure it through plate A
            Pin(self.b_adc, Pin.OUT, None, value=1)
            Pin(self.b_dig, Pin.OUT, None, value=0)
            Pin(self.a_dig, Pin.IN, None)
            raw_b = self._adc(self.a_adc)
            # contact: current from plate B through the contact into plate A
            Pin(self.a_dig, Pin.OUT, None, value=0)
            Pin(self.b_dig, Pin.OUT, None, value=1)
            ADC(Pin(self.b_adc))  # release plate B's analog pin
            z1 = self._adc(self.a_adc)
            z2 = self._adc(self.b_adc)
            if not self._pressed():  # released while measuring: the reading is not trustworthy
                return None
            return raw_a, raw_b, max(0, z2 - z1)
        finally:
            self.tft.restore_bus()


def scan_plates(tft):
    """Every pair of touch lines joined by a plate (a few hundred ohms). Nothing may touch the screen."""
    lines = sorted(TOUCH_LINES)
    joined = []
    for i, a in enumerate(lines):
        for b in lines[i + 1:]:
            for n in lines:
                Pin(n, Pin.IN, None)
            Pin(b, Pin.OUT, None, value=0)
            probe = Pin(a, Pin.IN, Pin.PULL_UP)
            time.sleep_us(300)
            if probe.value() == 0:
                joined.append((a, b))
    tft.restore_bus()
    return joined


def find_plates(joined):
    """Two separate joined pairs, each with one analog pin -> ((adc, other), (adc, other)), else None."""
    if len(joined) != 2 or set(joined[0]) & set(joined[1]):
        return None
    plates = []
    for a, b in joined:
        if a in ADC_PINS:
            plates.append((a, b))
        elif b in ADC_PINS:
            plates.append((b, a))
        else:
            return None
    return plates[0], plates[1]


def report_plates(joined):
    for a, b in joined:
        print("  joined: %s (GP%d) - %s (GP%d)" % (TOUCH_LINES[a], a, TOUCH_LINES[b], b))
    if not joined:
        print("  no joined lines found")
    if len(joined) == 2 and not set(joined[0]) & set(joined[1]):
        for a, b in joined:
            if a not in ADC_PINS and b not in ADC_PINS:
                print("  plate %s - %s has no analog pin: move the %s wire to GP28 (pin 34)"
                      % (TOUCH_LINES[a], TOUCH_LINES[b], TOUCH_LINES[a]))
                print("  and tell me, so the pin settings can be changed to match.")
    elif joined:
        print("  expected exactly two separate pairs (one per plate): send me these lines.")


# ============================================================================
#  Calibration: three marks give axis swap, direction and scale
# ============================================================================
def compute_cal(p_tl, p_tr, p_br, w, h, m=MARGIN):
    """Raw readings (raw_a, raw_b, ...) at the top-left, top-right and bottom-right marks
    -> CAL tuple, or None if the three readings do not describe a consistent panel."""
    a1, b1 = p_tl[0], p_tl[1]
    a2, b2 = p_tr[0], p_tr[1]
    a3, b3 = p_br[0], p_br[1]
    swap = abs(b2 - b1) > abs(a2 - a1)  # moving right changed raw_b more: the axes are swapped
    if swap:
        x0, x1 = b1, b2  # screen x from raw_b
        y0, y1 = a2, a3  # screen y from raw_a
        skew_x = abs(a2 - a1)  # the y reading must hardly change when moving right
        skew_y = abs(b3 - b2)  # the x reading must hardly change when moving down
    else:
        x0, x1 = a1, a2
        y0, y1 = b2, b3
        skew_x = abs(b2 - b1)
        skew_y = abs(a3 - a2)
    if abs(x1 - x0) < MIN_SPAN or abs(y1 - y0) < MIN_SPAN:
        return None
    if skew_x > CAL_SKEW * abs(y1 - y0) or skew_y > CAL_SKEW * abs(x1 - x0):
        return None
    return (1 if swap else 0, x0, x1, y0, y1, w, h, m)


def apply_cal(cal, raw_a, raw_b):
    swap, x0, x1, y0, y1, w, h, m = cal
    rx, ry = (raw_b, raw_a) if swap else (raw_a, raw_b)
    x = m + (rx - x0) * (w - 2 * m) // (x1 - x0)
    y = m + (ry - y0) * (h - 2 * m) // (y1 - y0)
    return max(0, min(w - 1, x)), max(0, min(h - 1, y))


def cross(tft, x, y, color):
    tft.fill_rect(x - 10, y, 21, 1, color)
    tft.fill_rect(x, y - 10, 1, 21, color)


def wait_release(touch):
    """Return once nothing has touched the screen for 300 ms."""
    quiet = 0
    while quiet < 15:
        quiet = 0 if touch.is_pressed() else quiet + 1
        time.sleep_ms(20)


def hold_reading(touch):
    """A fresh, firm, steady press -> median (raw_a, raw_b, z) and the spread of the hold window."""
    window = []
    landed = 0
    valid = 0
    while True:
        s = touch.sample()
        if s is None or s[2] > Z_MAX:
            window = []  # lifted or too light: start again
            landed = 0
        elif landed < 5:
            landed += 1  # the first readings after touch-down are still settling
        else:
            window.append(s)
            if len(window) > 15:
                window.pop(0)
            valid += 1
            if len(window) == 15:
                spread_a = max(r[0] for r in window) - min(r[0] for r in window)
                spread_b = max(r[1] for r in window) - min(r[1] for r in window)
                if spread_a <= STABLE_SPAN and spread_b <= STABLE_SPAN:
                    break
                if valid % 50 == 0:
                    print("    keep still and press firmly (spread a=%d b=%d, limit %d)"
                          % (spread_a, spread_b, STABLE_SPAN))
        time.sleep_ms(20)
    mid = len(window) // 2
    reading = tuple(sorted(r[i] for r in window)[mid] for i in range(3))
    return reading, spread_a, spread_b


def calibrate(tft, touch):
    w, h, m = tft.width, tft.height, MARGIN
    marks = ((m, m, "top-left"), (w - m, m, "top-right"), (w - m, h - m, "bottom-right"))
    while True:
        tft.fill_rect(0, 0, w, h, BLACK)
        tft.text("CALIBRATION", w // 2 - 88, h // 2 - 40, YELLOW, BLACK, 2)
        tft.text("Press each red + firmly, keep still", w // 2 - 140, h // 2, WHITE, BLACK, 1)
        tft.text("until it turns green, then lift", w // 2 - 124, h // 2 + 14, WHITE, BLACK, 1)
        raws = []
        for x, y, name in marks:
            wait_release(touch)
            cross(tft, x, y, RED)
            print("  press the %s mark firmly and keep still" % name)
            reading, spread_a, spread_b = hold_reading(touch)
            cross(tft, x, y, GREEN)
            print("    raw a=%d b=%d z=%d (spread a=%d b=%d) - lift now" % (
                reading[0], reading[1], reading[2], spread_a, spread_b))
            raws.append(reading)
            wait_release(touch)
        cal = compute_cal(raws[0], raws[1], raws[2], w, h, m)
        if cal is not None:
            return cal
        print("  calibration rejected: the three readings do not fit one panel - again")


# ============================================================================
#  Drawing test
# ============================================================================
def draw_test(tft, touch, cal):
    w, h = tft.width, tft.height
    clear_box = (w - 90, 4, 86, 30)

    def screen():
        tft.fill_rect(0, 0, w, h, BLACK)
        tft.fill_rect(clear_box[0], clear_box[1], clear_box[2], clear_box[3], GREY)
        tft.text("CLEAR", clear_box[0] + 3, clear_box[1] + 7, WHITE, GREY, 2)
        tft.text("Touch test: draw anywhere", 8, 10, CYAN, BLACK, 1)

    screen()
    last_status = time.ticks_ms()
    prev = None
    while True:
        s = touch.sample()
        if s is None or s[2] > Z_MAX:
            prev = None
        elif prev is None or abs(s[0] - prev[0]) > 60 or abs(s[1] - prev[1]) > 60:
            prev = s  # draw only when two readings in a row agree
        else:
            prev = s
            x, y = apply_cal(cal, s[0], s[1])
            bx, by, bw, bh = clear_box
            if bx <= x < bx + bw and by <= y < by + bh:
                screen()
                print("CLEAR")
                while touch.is_pressed():
                    time.sleep_ms(20)
                continue
            tft.fill_rect(x - 2, y - 2, 5, 5, RED)
            if time.ticks_diff(time.ticks_ms(), last_status) > 150:
                last_status = time.ticks_ms()
                status = "x=%3d y=%3d  raw=%4d,%4d  z=%4d" % (x, y, s[0], s[1], s[2])
                print(status)
                tft.text(status, 8, h - 14, YELLOW, BLACK, 1)
        time.sleep_ms(5)


def main():
    time.sleep_ms(500)
    tft = Tft()
    tft.hw_reset()
    ident = tft.read_id()
    variant = {0x9486: "9486", 0x9488: "9488", 0x9481: "9481"}.get(ident, VARIANT_FALLBACK)
    print("Controller ID 0x%04X -> init variant %s" % (ident, variant))
    tft.init(variant)
    tft.fill_rect(0, 0, tft.width, tft.height, BLACK)

    print("Plate scan (do not touch the screen):")
    joined = scan_plates(tft)
    report_plates(joined)
    plates = find_plates(joined)
    if plates is None:
        print("  FAIL: touch can not be measured with this wiring (see above).")
        tft.text("PLATE SCAN FAILED - see console", 20, 20, RED, BLACK, 2)
        return
    print("  PASS: plate A = %s + %s, plate B = %s + %s" % (
        TOUCH_LINES[plates[0][0]], TOUCH_LINES[plates[0][1]], TOUCH_LINES[plates[1][0]],
        TOUCH_LINES[plates[1][1]]))

    touch = Touch(tft, plates[0], plates[1])
    cal = CAL
    if cal is None:
        print("Calibration:")
        cal = calibrate(tft, touch)
        print("CAL = %s   <- send this to me; paste it into CAL to skip calibration" % (cal,))
    print("Drawing test: touch the screen (Ctrl+C to stop)")
    draw_test(tft, touch, cal)


if __name__ == "__main__":
    main()
