"""
lcd.py - 3.5" MCUFRIEND-style 8-bit parallel TFT (ILI9486 family) on the Pico 2 W.

Wiring (verified with bringup/parallel_tft_check.py and bringup/touch_check.py):

    LCD_RST  GP12      LCD_D0  GP0       LCD_D4  GP4
    LCD_CS   GP13      LCD_D1  GP27      LCD_D5  GP5
    LCD_RS   GP26      LCD_D2  GP2       LCD_D6  GP6
    LCD_WR   GP11      LCD_D3  GP3       LCD_D7  GP28
    LCD_RD   GP10      5V from the Node B 5 V rail, GND common

The touch panel shares RS, WR, D6 and D7 (touch.py); restore_bus() hands them back after a touch read.

The bus is driven through the SIO set/clear registers, masked, so the Wi-Fi chip's pins are never
touched. The inner loops come from lcd_fast.py (viper) when it compiles; otherwise the plain-Python
loops below are used. Set FAST = False if the fast bus ever shows garbage on your display.
"""

import os
import time
import framebuf
from array import array
from machine import Pin, mem32

FAST = True

LCD_RST = 12
LCD_CS = 13
LCD_RS = 26
LCD_WR = 11
LCD_RD = 10
DATA_PINS = (0, 27, 2, 3, 4, 5, 6, 28)  # GP number of LCD_D0 .. LCD_D7

ROTATION = 1  # landscape 480 x 320; the touch calibration in touch.py belongs to this rotation
INVERT = False
SWAP_RB = False

SIO_BASE = 0xD0000000
if "RP2350" in os.uname().machine:
    _SET, _CLR = SIO_BASE + 0x018, SIO_BASE + 0x020
else:
    _SET, _CLR = SIO_BASE + 0x014, SIO_BASE + 0x018
_IN = SIO_BASE + 0x004
WRM = 1 << LCD_WR
DMASK = 0
for _p in DATA_PINS:
    DMASK |= 1 << _p
LUT = array("I", [0] * 256)  # byte value -> GPIO mask of the data pins that must be high
for _v in range(256):
    _m = 0
    for _b in range(8):
        if _v & (1 << _b):
            _m |= 1 << DATA_PINS[_b]
    LUT[_v] = _m
CFG = array("I", [_SET, _CLR, DMASK | WRM, WRM])


def _py_write(cfg, lut, buf, n):
    st, cl, mask, wrm = cfg[0], cfg[1], cfg[2], cfg[3]
    m = mem32
    for i in range(n):
        m[cl] = mask
        m[st] = lut[buf[i]]
        m[st] = wrm


def _py_fill(cfg, hi, lo, n):
    st, cl, mask, wrm = cfg[0], cfg[1], cfg[2], cfg[3]
    m = mem32
    for _ in range(n):
        m[cl] = mask
        m[st] = hi
        m[st] = wrm
        m[cl] = mask
        m[st] = lo
        m[st] = wrm


_write, _fill, BUS = _py_write, _py_fill, "python"
if FAST:
    try:
        import lcd_fast

        _write, _fill, BUS = lcd_fast.write, lcd_fast.fill, "viper"
    except Exception as e:  # viper not available or failed to compile: keep the plain bus
        print("lcd: fast bus unavailable (%s), using the plain-Python bus" % e)

_VARIANT = {0x9486: "9486", 0x9488: "9488", 0x9481: "9481"}


class LCD:
    def __init__(self, variant=None):
        self.rst = Pin(LCD_RST, Pin.OUT, value=1)
        self.cs = Pin(LCD_CS, Pin.OUT, value=1)
        self.rs = Pin(LCD_RS, Pin.OUT, value=1)
        self.wr = Pin(LCD_WR, Pin.OUT, value=1)
        self.rd = Pin(LCD_RD, Pin.OUT, value=1)
        self.data = [Pin(p, Pin.OUT, value=0) for p in DATA_PINS]
        self.width, self.height = 320, 480
        self._b1 = bytearray(1)
        self._b4 = bytearray(4)
        self._pat = {}  # (font row byte, fg, bg, size) -> pixel bytes
        self.hw_reset()
        self.id = self.read_id()
        self.variant = variant or _VARIANT.get(self.id, "9486")
        self.init(self.variant)
        print("lcd: controller ID 0x%04X, init %s, %s bus" % (self.id, self.variant, BUS))

    # ── bus ──────────────────────────────────────────────────────────────────
    def restore_bus(self):
        """Give every shared line back to the display (after a touch measurement)."""
        self.rs.init(Pin.OUT, pull=None, value=1)
        self.cs.init(Pin.OUT, pull=None, value=1)
        self.wr.init(Pin.OUT, pull=None, value=1)
        for p in self.data:
            p.init(Pin.OUT, pull=None, value=0)

    def _command(self, c):  # CS must already be low
        self.rs(0)
        self._b1[0] = c
        _write(CFG, LUT, self._b1, 1)
        self.rs(1)

    def _data(self, buf):
        _write(CFG, LUT, buf, len(buf))

    def cmd(self, c, data=b""):
        self.cs(0)
        self._command(c)
        if data:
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
        """Register 0xD3: 0x9486, 0x9488 ... (needs LCD_RD on a Pico pin)."""
        self.cs(0)
        self._command(0xD3)
        for p in self.data:
            p.init(Pin.IN)
        vals = []
        for _ in range(4):  # dummy, 0x00, high byte, low byte
            self.rd(0)
            time.sleep_us(5)
            raw = mem32[_IN]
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

    # ── drawing ──────────────────────────────────────────────────────────────
    def _window(self, x0, y0, x1, y1):  # CS must already be low
        b = self._b4
        self._command(0x2A)
        b[0], b[1], b[2], b[3] = x0 >> 8, x0 & 0xFF, x1 >> 8, x1 & 0xFF
        self._data(b)
        self._command(0x2B)
        b[0], b[1], b[2], b[3] = y0 >> 8, y0 & 0xFF, y1 >> 8, y1 & 0xFF
        self._data(b)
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
        _fill(CFG, LUT[color >> 8], LUT[color & 0xFF], w * h)
        self.cs(1)

    def text(self, s, x, y, fg, bg, size=1):
        """Built-in 8 x 8 font, each pixel drawn size x size."""
        if not s:
            return
        w = 8 * len(s)
        if x + w * size > self.width or y + 8 * size > self.height:
            return
        mono = bytearray(w)  # w / 8 bytes per row x 8 rows
        fb = framebuf.FrameBuffer(mono, w, 8, framebuf.MONO_HLSB)
        fb.text(s, 0, 0, 1)
        if len(self._pat) > 512:
            self._pat = {}
        pat = self._pat
        fgb = bytes((fg >> 8, fg & 0xFF)) * size
        bgb = bytes((bg >> 8, bg & 0xFF)) * size
        nb = w // 8
        self.cs(0)
        self._window(x, y, x + w * size - 1, y + 8 * size - 1)
        for row in range(8):
            line = bytearray()
            for v in mono[row * nb:(row + 1) * nb]:
                key = (v, fg, bg, size)
                p = pat.get(key)
                if p is None:
                    p = bytearray()
                    for bit in range(8):
                        p += fgb if v & (0x80 >> bit) else bgb
                    pat[key] = p
                line += p
            for _ in range(size):
                self._data(line)
        self.cs(1)
