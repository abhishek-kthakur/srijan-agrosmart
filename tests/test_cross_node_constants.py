"""Guards the values that must agree between nodes but are defined separately on each.

    python -I tests/test_cross_node_constants.py

Each node is a separate sketch with its own config.h, so nothing at compile time stops two copies of a
shared value from drifting apart. A drift here does not fail any build; it fails in the field (radios that
never hear each other, a dose sized for the wrong pump, a battery limit that disagrees between the node
that decides and the node that pumps). This test reads the headers and fails instead.
"""
import os
import re
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))

_NUMBER = re.compile(r"^\s*#define\s+(\w+)\s+\(?\s*([-+]?(?:0x[0-9A-Fa-f]+|\d+\.?\d*(?:[eE][-+]?\d+)?))[fFuUlL]*\s*\)?")


def defines(relpath):
    """Numeric #defines of one source file, as floats (int and hex included)."""
    out = {}
    with open(os.path.join(ROOT, relpath), encoding="utf-8") as f:
        for line in f:
            m = _NUMBER.match(line)
            if m:
                text = m.group(2)
                out[m.group(1)] = float(int(text, 16)) if text.lower().startswith("0x") else float(text)
    return out


A = defines("AgroSmart_NodeA/config.h")
B = defines("AgroSmart_NodeB/config.h")
B_PINS = defines("AgroSmart_NodeB/pins.h")
C = defines("AgroSmart_NodeC/config.h")
C_COMMS = defines("AgroSmart_NodeC/comms.cpp")


def get(table, name, where):
    if name not in table:
        raise AssertionError("%s is not defined (as a number) in %s" % (name, where))
    return table[name]


class RadioSettings(unittest.TestCase):
    """All three radios must use the same channel and modulation or they never hear each other."""

    # setting -> name on Node A, name on Node B and Node C
    SETTINGS = {
        "frequency": ("LORA_FREQ_HZ", "LORA_FREQUENCY_HZ"),
        "spreading factor": ("LORA_SF", "LORA_SPREADING_FACTOR"),
        "bandwidth": ("LORA_SIGNAL_BANDWIDTH", "LORA_SIGNAL_BANDWIDTH"),
        "coding rate": ("LORA_CODING_RATE", "LORA_CODING_RATE"),
        "sync word": ("LORA_SYNC_WORD", "LORA_SYNC_WORD"),
        "preamble length": ("LORA_PREAMBLE_LENGTH", "LORA_PREAMBLE_LENGTH"),
    }

    def test_nodes_a_b_c_use_identical_radio_settings(self):
        for setting, (name_a, name_bc) in self.SETTINGS.items():
            a = get(A, name_a, "Node A config.h")
            b = get(B, name_bc, "Node B config.h")
            c = get(C, name_bc, "Node C config.h")
            self.assertEqual(a, b, "%s: Node A %g != Node B %g" % (setting, a, b))
            self.assertEqual(b, c, "%s: Node B %g != Node C %g" % (setting, b, c))


class PumpAndDose(unittest.TestCase):
    def test_pump_flow_rate_is_the_same_on_b_and_c(self):
        # Node B sizes the largest dose from it; Node C estimates runtime from it.
        self.assertEqual(get(B, "PUMP_RATED_LPM", "Node B config.h"),
                         get(C, "PUMP_FLOW_RATE_ESTIMATE_LPM", "Node C config.h"))

    def test_node_b_never_orders_beyond_node_c_ceilings(self):
        runtime_b = get(B, "MAX_IRRIGATION_RUNTIME_SEC", "Node B config.h")
        self.assertLessEqual(runtime_b, get(C, "ABSOLUTE_MAX_RUNTIME_SEC", "Node C config.h"),
                             "Node B would command a runtime Node C cuts short")
        largest_dose_l = get(B, "PUMP_RATED_LPM", "Node B config.h") * runtime_b / 60.0
        self.assertLessEqual(largest_dose_l, get(C, "ABSOLUTE_MAX_VOLUME_L", "Node C config.h"),
                             "Node B's largest dose exceeds Node C's volume ceiling")


class Battery(unittest.TestCase):
    def test_low_battery_limit_is_the_same_on_b_and_c(self):
        # Node C reports low battery at its limit; Node B closes the irrigation gate at its own.
        self.assertAlmostEqual(get(B, "BATTERY_LOW_VOLTAGE", "Node B config.h"),
                               get(C, "NODEC_BATTERY_LOW_THRESHOLD", "Node C config.h"), places=3)

    def test_recovery_voltage_is_above_the_low_limit(self):
        self.assertGreater(get(B, "BATTERY_RECOVERY_VOLTAGE", "Node B config.h"),
                           get(B, "BATTERY_LOW_VOLTAGE", "Node B config.h"))


class CommandFreshnessToken(unittest.TestCase):
    """Node C rotates its token every heartbeat and accepts the current or the previous one.
    Node B sends a token up to CHALLENGE_MAX_AGE_MS old."""

    def setUp(self):
        self.max_age = get(B, "CHALLENGE_MAX_AGE_MS", "Node B config.h")
        self.period = get(C, "HEARTBEAT_INTERVAL_MS", "Node C config.h")
        self.jitter = get(C_COMMS, "HEARTBEAT_JITTER_MS", "Node C comms.cpp")

    def test_a_fresh_token_is_always_available(self):
        # The longest gap between two heartbeats must be shorter than the age limit,
        # or Node B regularly holds no usable token and blocks irrigation.
        self.assertLess(self.period + self.jitter, self.max_age)

    def test_a_token_node_b_still_uses_is_still_accepted(self):
        # Within max_age Node C may rotate at most once more (current + previous accepted),
        # so two of its shortest heartbeat periods must cover the whole age limit.
        self.assertLessEqual(self.max_age, 2 * (self.period - self.jitter))


class PicoLink(unittest.TestCase):
    def test_uart_baud_rate_matches(self):
        with open(os.path.join(ROOT, "AgroSmart_PicoHMI/pilink.py"), encoding="utf-8") as f:
            m = re.search(r"def __init__\(self[^)]*\bbaud=(\d+)", f.read())
        self.assertIsNotNone(m, "PiLink baud default not found in pilink.py")
        self.assertEqual(float(m.group(1)), get(B_PINS, "PILINK_BAUD", "Node B pins.h"))


if __name__ == "__main__":
    unittest.main(verbosity=1)
