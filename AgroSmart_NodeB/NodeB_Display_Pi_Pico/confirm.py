"""
confirm.py - two-step confirmation gate for the Pico HMI.

Pure logic with no hardware imports, so it can be unit-tested on a PC
(see tests/test_confirm.py). main.py passes in time.ticks_diff.

IRRIGATE NOW starts the pump, so one stray touch must not trigger it: the first
tap arms the gate, a second tap within `window_ms` confirms. EMERGENCY STOP must
NOT use this gate - stopping always has to be a single tap.
"""


class ConfirmGate:
    def __init__(self, window_ms, ticks_diff):
        self._window = window_ms
        self._diff = ticks_diff        # callable(a, b) -> a - b, wrap-safe
        self._armed_at = None

    def tap(self, now_ms):
        """Return True if this tap confirms an armed action.

        Return False if it only arms the gate (first tap, or a tap after the
        previous arming expired - which re-arms for a fresh window)."""
        if self._armed_at is not None and self._diff(now_ms, self._armed_at) <= self._window:
            self._armed_at = None
            return True
        self._armed_at = now_ms
        return False

    def armed(self, now_ms):
        """True while a confirming tap would still be accepted."""
        if self._armed_at is None:
            return False
        if self._diff(now_ms, self._armed_at) > self._window:
            self._armed_at = None      # expired
            return False
        return True

    def cancel(self):
        self._armed_at = None
