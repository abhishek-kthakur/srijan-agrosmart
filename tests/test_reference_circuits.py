"""Guards the reference circuits (docs/circuits) against the firmware pin maps and against wiring mistakes.

    python -I tests/test_reference_circuits.py

tools/gen_reference_circuits.py draws each sheet with the same calls that build its netlist. This test builds every
sheet and checks: the generator's electrical and drawing checks report nothing, the committed SVG files and
README.md are what the generator produces today (so a pins.h change can not leave a stale drawing behind), and the
checks themselves catch the faults they exist for.
"""
import importlib.util
import os
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))


def load_generator():
    spec = importlib.util.spec_from_file_location("gen_rc", os.path.join(ROOT, "tools", "gen_reference_circuits.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


class ReferenceCircuits(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.g = load_generator()
        cls.results = cls.g.build()
        cls.by_no = {sh.no: (sh, D) for _, sh, D, _ in cls.results}

    def test_no_errors(self):
        for fname, sh, D, errs in self.results:
            self.assertEqual(errs, [], "%s: %s" % (fname, errs))

    def test_committed_files_are_current(self):
        for fname, sh, D, errs in self.results:
            with open(os.path.join(self.g.OUT, fname), encoding="utf-8") as fh:
                self.assertEqual(fh.read(), sh.svg(), "%s is stale: run tools/gen_reference_circuits.py" % fname)
        with open(os.path.join(self.g.OUT, "README.md"), encoding="utf-8") as fh:
            self.assertEqual(fh.read(), self.g.readme(self.results), "docs/circuits/README.md is stale")

    def test_node_a_rs485_receive_is_level_shifted(self):
        sh, D = self.by_no["RC-01"]
        rx = "GPIO%d" % D.pins_h["RX2_PIN"]
        net = D.pinnet["A1." + rx]
        self.assertNotIn("A3.RO", D.nets[net], "MAX485 RO must not reach GPIO %s directly" % rx)
        self.assertIn("R1.1", D.nets[net])
        self.assertIn("R2.1", D.nets[net])
        self.assertEqual(D.pinnet["A3.RO"], D.pinnet["R1.2"])
        self.assertEqual(D.pinnet["A3.VCC"], "+5V")

    def test_every_esp32_gpio_matches_pins_h(self):
        for no in ("RC-01", "RC-02", "RC-04"):
            sh, D = self.by_no[no]
            gpios = {k.split(".", 1)[1] for k in D.pinnet if k.startswith("A1.GPIO")}
            self.assertEqual(gpios, {"GPIO%d" % v for v in D.pins_h.values()}, no)

    def test_checks_catch_a_5v_output_on_a_3v3_pin(self):
        D = self.g.Design("T", "fault injection")
        D.part("U1", "5 V part", "", [("OUT", ("OUT", "o5"))], "Modules")
        D.part("U2", "ESP32", "", [("IO", ("IO", "io33"))], "Modules")
        D.conn("SIG", "U1", "OUT")
        D.conn("SIG", "U2", "IO")
        self.assertTrue(any("5 V output" in e for e in D.check()))

    def test_checks_catch_a_supply_out_of_range(self):
        D = self.g.Design("T", "fault injection")
        D.part("U1", "3.3 V sensor", "", [("VCC", ("VCC", ("sup", 1.71, 3.6))), ("GND", ("GND", "gnd"))], "Modules")
        D.part("U2", "regulator", "", [("OUT", ("OUT", "src")), ("GND", ("GND", "gnd"))], "Power")
        D.conn("+5V", "U1", "VCC")
        D.conn("+5V", "U2", "OUT")
        D.conn("GND", "U1", "GND")
        D.conn("GND", "U2", "GND")
        self.assertTrue(any("needs 1.71-3.60 V" in e for e in D.check()))

    def test_drawing_check_catches_a_dangling_wire_and_a_crossing(self):
        D = self.g.Design("T", "fault injection")
        sh = self.g.Sheet("T", "t", 1, D)
        sh.wire("A", (0, 0), (10, 0))
        sh.wire("B", (5, -5), (5, 5))
        errs = sh.geo_check()
        self.assertTrue(any("not connected" in e for e in errs))
        self.assertTrue(any("cross" in e for e in errs))


if __name__ == "__main__":
    unittest.main()
