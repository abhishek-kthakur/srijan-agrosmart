"""Host-side tests for confirm.ConfirmGate. Run on a PC:  python tests/test_confirm.py"""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from confirm import ConfirmGate  # noqa: E402

# Wrap-safe difference like MicroPython's time.ticks_diff on a 30-bit tick counter.
_PERIOD = 1 << 30


def ticks_diff(a, b):
    return ((a - b + (_PERIOD >> 1)) % _PERIOD) - (_PERIOD >> 1)


WINDOW = 4000


class ConfirmGateTest(unittest.TestCase):
    def gate(self):
        return ConfirmGate(WINDOW, ticks_diff)

    def test_first_tap_only_arms(self):
        g = self.gate()
        self.assertFalse(g.tap(1000))
        self.assertTrue(g.armed(1001))

    def test_second_tap_within_window_confirms(self):
        g = self.gate()
        g.tap(1000)
        self.assertTrue(g.tap(1000 + WINDOW))          # boundary is inclusive

    def test_confirmation_is_single_use(self):
        g = self.gate()
        g.tap(0)
        self.assertTrue(g.tap(100))
        self.assertFalse(g.armed(101))
        self.assertFalse(g.tap(200))                    # needs arming again

    def test_tap_after_expiry_rearms_instead_of_confirming(self):
        g = self.gate()
        g.tap(0)
        self.assertFalse(g.tap(WINDOW + 1))             # expired -> arms again
        self.assertTrue(g.armed(WINDOW + 2))
        self.assertTrue(g.tap(WINDOW + 500))            # confirms the new arming

    def test_armed_expires(self):
        g = self.gate()
        g.tap(0)
        self.assertTrue(g.armed(WINDOW))
        self.assertFalse(g.armed(WINDOW + 1))

    def test_cancel_disarms(self):
        g = self.gate()
        g.tap(0)
        g.cancel()
        self.assertFalse(g.armed(1))
        self.assertFalse(g.tap(2))                      # arms, does not confirm

    def test_never_confirms_without_arming(self):
        g = self.gate()
        self.assertFalse(g.tap(123456))

    def test_tick_counter_wraparound(self):
        g = self.gate()
        start = _PERIOD - 1000                          # 1 s before the counter wraps
        g.tap(start)
        self.assertTrue(g.tap((start + 2000) % _PERIOD))    # 2 s later, after the wrap


if __name__ == "__main__":
    unittest.main(verbosity=2)
