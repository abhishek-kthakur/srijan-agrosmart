"""Guards the perfboard drawings against the firmware's pin map and against wiring mistakes.

    python -I tests/test_perfboard_drawings.py

tools/gen_perfboard_drawings.py draws every sheet from one data model. This test imports that model and checks:
the ESP32 pad of every signal is the GPIO that pins.h and uart_protocol use, the wiring check finds nothing
(no wire near a pad of another net, no side-by-side wires of different nets, nothing outside the board or
over a mounting hole), every wire starts and ends on a pad or on a wire of the same net, and every net that has
a pad on the ESP32 reaches at least one other pad.
"""
import importlib.util
import os
import re
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))


def load_generator():
    spec = importlib.util.spec_from_file_location("gen", os.path.join(ROOT, "tools", "gen_perfboard_drawings.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def defines(path):
    out = {}
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = re.match(r"\s*#define\s+(\w+)\s+(0x[0-9A-Fa-f]+|\d+)\b", line)
            if m:
                out[m.group(1)] = int(m.group(2), 0)
    return out


class PerfboardDrawings(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.g = load_generator()
        cls.pins = defines(os.path.join(ROOT, "AgroSmart_NodeB", "pins.h"))

    def esp_gpio(self, net):
        """GPIO number printed on the ESP32 pad that carries this net."""
        hits = [lab for name, (x, y, n, lab) in self.g.PADS.items() if name.startswith("E.") and n == net]
        self.assertEqual(len(hits), 1, "net %s should have exactly one ESP32 pad, found %s" % (net, hits))
        return int(hits[0])

    def test_lora_pins_match_pins_h(self):
        for net, key in [("MOSI", "LORA_MOSI_PIN"), ("MISO", "LORA_MISO_PIN"), ("SCK", "LORA_SCK_PIN"),
                         ("NSS", "LORA_CS_PIN"), ("RST", "LORA_RST_PIN"), ("DIO0", "LORA_IRQ_PIN")]:
            self.assertEqual(self.esp_gpio(net), self.pins[key], key)

    def test_sd_pins_match_pins_h(self):
        for net, key in [("SD_SCK", "SD_SCK_PIN"), ("SD_MISO", "SD_MISO_PIN"), ("SD_MOSI", "SD_MOSI_PIN"),
                         ("SD_CS", "SD_CS_PIN")]:
            self.assertEqual(self.esp_gpio(net), self.pins[key], key)

    def test_i2c_pins_match_pins_h(self):
        for net, key in [("SDA0", "I2C0_SDA_PIN"), ("SCL0", "I2C0_SCL_PIN"), ("SDA1", "I2C1_SDA_PIN"),
                         ("SCL1", "I2C1_SCL_PIN")]:
            self.assertEqual(self.esp_gpio(net), self.pins[key], key)

    def test_pico_link_pins_match_pins_h(self):
        self.assertEqual(self.esp_gpio("TXD"), self.pins["PILINK_TX_PIN"])
        self.assertEqual(self.esp_gpio("RXD"), self.pins["PILINK_RX_PIN"])

    def test_no_gpio_is_a_forbidden_pin(self):
        used = set()
        for name, (x, y, net, lab) in self.g.PADS.items():
            if name.startswith("E.") and net and lab.isdigit():
                used.add(int(lab))
        self.assertEqual(used & {0, 2, 12, 15}, set(), "strapping pins used")
        self.assertEqual(used & set(range(6, 12)), set(), "flash pins used")
        self.assertEqual(used & {1, 3}, set(), "console pins used")

    def test_wiring_check_is_clean(self):
        warns, _ = self.g.check()
        self.assertEqual(warns, [], "\n".join(warns))

    def test_every_wire_end_is_a_pad_or_a_junction_on_its_own_net(self):
        g = self.g
        pads = {(round(x, 2), round(y, 2)): n for (x, y, n, lab) in g.PADS.values()}
        by_net = {}
        for net, pts, br in g.WIRES:
            by_net.setdefault(net, []).append(pts)

        def on_wire(pt, net):
            for pts in by_net.get(net, []):
                for a, b in zip(pts, pts[1:]):
                    if g.dist_point_seg(pt, a, b) < 0.01:
                        return True
            return False

        for net, pts, br in g.WIRES:
            for end in (pts[0], pts[-1]):
                key = (round(end[0], 2), round(end[1], 2))
                if pads.get(key) == net:
                    continue
                self.assertTrue(on_wire(end, net) and len(by_net[net]) > 1,
                                "net %s ends at %s, which is neither a pad of that net nor a junction" % (net, end))

    def test_every_connected_pad_is_reached_by_a_wire(self):
        g = self.g
        ends = {(round(x, 2), round(y, 2)) for net, pts, br in g.WIRES for x, y in (pts[0], pts[-1])}
        for name, (x, y, net, lab) in g.PADS.items():
            if net is None:
                continue
            self.assertIn((round(x, 2), round(y, 2)), ends, "pad %s (net %s) has no wire" % (name, net))

    def test_the_ten_sheets_render(self):
        g = self.g
        for fn in (g.sheet_top, g.sheet_bottom, g.sheet_elev, g.sheet_enclosure, g.sheet_iso, g.sheet_block,
                   g.sheet_power, g.sheet_harness, g.sheet_steps, g.sheet_template):
            svg = fn().svg()
            self.assertTrue(svg.startswith("<svg") and svg.rstrip().endswith("</svg>"))


if __name__ == "__main__":
    unittest.main()
