"""PC stand-ins for the MicroPython-only pieces, shared by the HMI host tests and the screen renderer."""
import os
import struct
import sys
import types

PICO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))


def install_micropython_stubs():
    """Let pilink.py (and everything above it) import on a PC."""
    sys.modules.setdefault("ustruct", struct)
    machine = types.ModuleType("machine")

    class UART:
        def __init__(self, *a, **k):
            raise RuntimeError("no real UART on a PC: pass uart= to PiLink")

    machine.UART = UART
    machine.Pin = lambda *a, **k: None
    sys.modules["machine"] = machine
    if PICO not in sys.path:
        sys.path.insert(0, PICO)


class RecordingLCD:
    """Records every draw call and fails on anything outside the 480 x 320 screen."""

    width, height = 480, 320

    def __init__(self):
        self.calls = []
        self.texts = []  # (s, x, y, size)
        self.errors = []

    def _check(self, what, x, y, w, h):
        if x < 0 or y < 0 or w < 0 or h < 0 or x + w > self.width or y + h > self.height:
            self.errors.append("%s out of screen: x=%d y=%d w=%d h=%d" % (what, x, y, w, h))

    def fill_rect(self, x, y, w, h, c):
        self._check("fill_rect", x, y, w, h)
        self.calls.append(("fill", x, y, w, h, c))

    def text(self, s, x, y, fg, bg, size=1):
        self._check("text %r" % s, x, y, len(s) * 8 * size, 8 * size)
        self.calls.append(("text", s, x, y, fg, bg, size))
        self.texts.append((s, x, y, size))

    def all_text(self):
        return " | ".join(t[0] for t in self.texts)


class Clock:
    """Monotonic test clock in ms."""

    def __init__(self, t=0):
        self.t = t

    def __call__(self):
        return self.t

    def advance(self, ms):
        self.t += ms
        return self.t
