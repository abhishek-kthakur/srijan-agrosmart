"""
Parallel TFT check - Pico 2 W (MicroPython). Display only: no touch, no ESP32 link.

For a 3.5" MCUFRIEND-style 8-bit parallel shield (ILI9486 / ILI9488 / ILI9481 family, 320 x 480).
Wiring (shield pin -> Pico GP number; the same map the touch test uses, so the shield never needs
rewiring when touch is added):

    LCD_RST  GP12      LCD_D0  GP0       LCD_D4  GP4       5V   -> VBUS (pin 40)
    LCD_CS   GP13      LCD_D1  GP27      LCD_D5  GP5       GND  -> GND
    LCD_RS   GP26      LCD_D2  GP2       LCD_D6  GP6       3V3  -> see the notes sent with this file
    LCD_WR   GP11      LCD_D3  GP3       LCD_D7  GP28
    LCD_RD   GP10

Run it from Thonny (Run current script). For each controller variant in VARIANTS it resets the
display, runs its init sequence, then draws: solid red / green / blue / white / black, colour
bars, a grey ramp, a frame with corner marks and text. Each variant is held for HOLD_S seconds
and every step is printed, so you can tell which variant shows a picture.

What to look for
    nothing but grey/white for every variant   wiring or power: check the 5 wires RST/RS/WR/CS/D0..D7,
                                                and that the controller has 3.3 V (see the notes sent
                                                with this file)
    a picture, but red and blue swapped        set SWAP_RB = True
    colours look inverted (white shows black)  set INVERT = True
    text mirrored or upside down               change ROTATION (0..3)

The controller's ID register is read and printed first (0x9486, 0x9488, 0x9481 ...), which tells you
which variant to keep. 0x0000, 0xFFFF or 0xD3D3 means the controller is not answering at all.

The bus is written with SIO set/clear registers (masked, so the Wi-Fi chip's pins are never
touched). It is deliberately simple and slow (plain Python, a few seconds per full-screen fill)
so timing can not be the reason a test fails.
"""

import os
import time
import framebuf
from array import array
from machine import Pin, mem32

# ============================================================================
#  Settings
# ============================================================================
LCD_RST = 12
LCD_CS = 13
LCD_RS = 26  # also called D/C: low = command, high = data
LCD_WR = 11
LCD_RD = 10  # None if RD is tied to 3V3 instead (then the controller ID can not be read)
DATA_PINS = (0, 27, 2, 3, 4, 5, 6, 28)  # GP number of LCD_D0 .. LCD_D7

VARIANTS = ("9486", "9488", "9481", "min")
HOLD_S = 6  # seconds the final screen of each variant stays up
ROTATION = 1  # 0..3; 1 = landscape 480 x 320
INVERT = False
SWAP_RB = False

BLACK = 0x0000
WHITE = 0xFFFF
RED = 0xF800
GREEN = 0x07E0
BLUE = 0x001F
YELLOW = 0xFFE0
CYAN = 0x07FF
MAGENTA = 0xF81F

# ============================================================================
#  Fast bus access (RP2040 and RP2350 differ in the SIO register offsets)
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


def rgb565(r, g, b):
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)


class Tft:
    def __init__(self):
        self.rst = Pin(LCD_RST, Pin.OUT, value=1)
        self.cs = Pin(LCD_CS, Pin.OUT, value=1)
        self.rs = Pin(LCD_RS, Pin.OUT, value=1)
        self.wr = Pin(LCD_WR, Pin.OUT, value=1)
        self.rd = Pin(LCD_RD, Pin.OUT, value=1) if LCD_RD is not None else None
        self.data = [Pin(p, Pin.OUT, value=0) for p in DATA_PINS]
        self.width, self.height = 320, 480

    # ---- bus -------------------------------------------------------------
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

    # ---- reset and identification ---------------------------------------
    def hw_reset(self):
        self.rst(1)
        time.sleep_ms(5)
        self.rst(0)
        time.sleep_ms(20)
        self.rst(1)
        time.sleep_ms(150)

    def read_id(self):
        """Register 0xD3 -> 0x9486 / 0x9488 ... Only possible when RD is wired to a Pico pin."""
        if self.rd is None:
            return None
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

    # ---- init sequences --------------------------------------------------
    def init(self, name):
        """Reset, run the init sequence of one controller variant, switch the display on."""
        self.hw_reset()
        self.cmd(0x01)  # software reset
        time.sleep_ms(150)
        self.cmd(0x11)  # sleep out
        time.sleep_ms(150)
        if name == "9486":
            self.cmd(0x3A, b"\x55")  # 16 bit colour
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
        else:  # "min": colour format only
            self.cmd(0x3A, b"\x55")
        self.cmd(0x21 if INVERT else 0x20)  # inversion on / off
        self.set_rotation(ROTATION)
        self.cmd(0x29)  # display on
        time.sleep_ms(50)

    def set_rotation(self, r):
        mad = (0x48, 0x28, 0x88, 0xE8)[r & 3]  # MY=0x80 MX=0x40 MV=0x20 BGR=0x08
        if SWAP_RB:
            mad ^= 0x08
        self.cmd(0x36, bytes((mad,)))
        if r & 1:
            self.width, self.height = 480, 320
        else:
            self.width, self.height = 320, 480

    # ---- drawing ---------------------------------------------------------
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
        n = w * h
        m = mem32
        clr = A_CLR
        st = A_SET
        if hi == lo:  # same byte twice: put it on the bus once, only strobe WR
            m[clr] = mask
            m[st] = hi
            m[st] = WRM
            for _ in range(n * 2 - 1):
                m[clr] = WRM
                m[st] = WRM
        else:
            for _ in range(n):
                m[clr] = mask
                m[st] = hi
                m[st] = WRM
                m[clr] = mask
                m[st] = lo
                m[st] = WRM
        self.cs(1)

    def fill_screen(self, color):
        self.fill_rect(0, 0, self.width, self.height, color)

    def frame(self, x, y, w, h, t, color):
        self.fill_rect(x, y, w, t, color)
        self.fill_rect(x, y + h - t, w, t, color)
        self.fill_rect(x, y, t, h, color)
        self.fill_rect(x + w - t, y, t, h, color)

    def text(self, s, x, y, fg=WHITE, bg=BLACK, size=1):
        """Built-in 8 x 8 font, scaled by size."""
        w = 8 * len(s)
        buf = bytearray(w)  # w / 8 bytes per row x 8 rows
        fb = framebuf.FrameBuffer(buf, w, 8, framebuf.MONO_HLSB)
        fb.fill(0)
        fb.text(s, 0, 0, 1)
        fgb = bytes((fg >> 8, fg & 0xFF)) * size
        bgb = bytes((bg >> 8, bg & 0xFF)) * size
        total_w = w * size
        total_h = 8 * size
        if x + total_w > self.width or y + total_h > self.height:
            return
        self.cs(0)
        self._window(x, y, x + total_w - 1, y + total_h - 1)
        for row in range(8):
            line = bytearray()
            for col in range(w):
                line += fgb if fb.pixel(col, row) else bgb
            for _ in range(size):
                self._data(line)
        self.cs(1)


# ============================================================================
#  Test pictures
# ============================================================================
def solid_colours(tft):
    for name, color in (("RED", RED), ("GREEN", GREEN), ("BLUE", BLUE), ("WHITE", WHITE), ("BLACK", BLACK)):
        print("   solid", name)
        tft.fill_screen(color)
        time.sleep_ms(900)


def colour_bars(tft):
    print("   colour bars: white yellow cyan green magenta red blue black")
    bars = (WHITE, YELLOW, CYAN, GREEN, MAGENTA, RED, BLUE, BLACK)
    bw = tft.width // len(bars)
    for i, c in enumerate(bars):
        tft.fill_rect(i * bw, 0, bw, tft.height, c)
    time.sleep_ms(2500)


def grey_ramp(tft):
    print("   grey ramp, black to white")
    tft.fill_screen(BLACK)
    for x in range(tft.width):
        v = x * 255 // (tft.width - 1)
        tft.fill_rect(x, tft.height // 4, 1, tft.height // 2, rgb565(v, v, v))
    time.sleep_ms(2500)


def final_screen(tft, name):
    print("   frame, corner marks and text")
    tft.fill_screen(BLACK)
    tft.frame(0, 0, tft.width, tft.height, 3, WHITE)
    for cx, cy, c in ((6, 6, RED), (tft.width - 22, 6, GREEN),
                      (6, tft.height - 22, BLUE), (tft.width - 22, tft.height - 22, YELLOW)):
        tft.fill_rect(cx, cy, 16, 16, c)  # top-left red, top-right green, bottom-left blue, bottom-right yellow
    tft.text("DISPLAY OK? variant " + name, 30, 30, WHITE, BLACK, 2)
    tft.text("%d x %d  rotation %d" % (tft.width, tft.height, ROTATION), 30, 60, CYAN, BLACK, 2)
    tft.text("ABCDEFGHIJKLMNOPQRSTUVWXYZ", 30, 100, WHITE, BLACK, 1)
    tft.text("abcdefghijklmnopqrstuvwxyz 0123456789", 30, 120, WHITE, BLACK, 1)
    tft.text("RED", 30, 160, RED, BLACK, 3)
    tft.text("GREEN", 130, 160, GREEN, BLACK, 3)
    tft.text("BLUE", 270, 160, BLUE, BLACK, 3)
    tft.text("Corners: TL red, TR green, BL blue, BR yellow", 30, 220, YELLOW, BLACK, 1)


def run_variant(tft, name):
    print("\n=== variant %s ===" % name)
    tft.init(name)
    solid_colours(tft)
    colour_bars(tft)
    grey_ramp(tft)
    final_screen(tft, name)
    time.sleep(HOLD_S)


def main():
    time.sleep_ms(500)
    tft = Tft()
    print("Parallel TFT check: RST=GP%d CS=GP%d RS=GP%d WR=GP%d RD=%s data(D0..D7)=%s"
          % (LCD_RST, LCD_CS, LCD_RS, LCD_WR, "tied high" if LCD_RD is None else "GP%d" % LCD_RD, DATA_PINS))
    tft.hw_reset()
    ident = tft.read_id()
    if ident is None:
        print("RD is not wired to a Pico pin: the controller ID can not be read.")
    else:
        print("Controller ID register: 0x%04X" % ident)
    for name in VARIANTS:
        run_variant(tft, name)
    print("\nDone. Tell me which variant (if any) showed colours, and what it looked like.")


if __name__ == "__main__":
    main()
