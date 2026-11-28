"""Guards the Node A and Node C pin maps against ESP32 rules and against their wiring documents.

    python -I tests/test_pin_map_nodes.py

Same idea as test_pin_map.py (Node B): a wiring mistake must not be reintroduced by a code edit, and the
wiring page must list the pins the firmware really uses.
"""
import os
import re
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))

INPUT_ONLY = set(range(34, 40))      # GPIO 34-39 have no output driver
STRAPPING = {0, 2, 12, 15}           # boot-mode / flash-voltage / boot-log pins
FLASH = set(range(6, 12))            # connected to the SPI flash
USB_UART = {1, 3}                    # console
NOT_ON_MODULE = {20, 24, 28, 29, 30, 31}

NODES = {
    "AgroSmart_NodeA": {
        "doc": "hardware/node-a-wiring.md",
        "pins": ["LORA_SCK_PIN", "LORA_MISO_PIN", "LORA_MOSI_PIN", "LORA_SS_PIN", "LORA_RST_PIN", "LORA_DIO0_PIN",
                 "RE_DE_PIN", "RX2_PIN", "TX2_PIN", "GPS_RX_PIN", "GPS_TX_PIN",
                 "PIN_LED_WHITE", "PIN_LED_GREEN", "PIN_LED_YELLOW", "PIN_LED_RED"],
        "inputs": {"LORA_MISO_PIN", "LORA_DIO0_PIN", "RX2_PIN", "GPS_RX_PIN"},
        # Named, documented exceptions to the strapping-pin rule: signal -> GPIO.
        "strapping_exceptions": {"LORA_DIO0_PIN": 2},
        "vspi": {"LORA_SCK_PIN": 18, "LORA_MISO_PIN": 19, "LORA_MOSI_PIN": 23, "LORA_SS_PIN": 5},
        "fixed": {"RX2_PIN": 16, "TX2_PIN": 17},
    },
    "AgroSmart_NodeC": {
        "doc": "hardware/node-c-wiring-and-safety.md",
        "pins": ["LORA_SCK_PIN", "LORA_MISO_PIN", "LORA_MOSI_PIN", "LORA_SS_PIN", "LORA_RST_PIN", "LORA_DIO0_PIN",
                 "PUMP_RELAY_PIN", "VALVE_ZONE_1_PIN", "VALVE_ZONE_2_PIN", "FLOW_PULSE_PIN", "ACS712_PIN",
                 "INA219_SDA_PIN", "INA219_SCL_PIN", "LED_RX_PIN", "LED_PUMP_PIN"],
        "inputs": {"LORA_MISO_PIN", "LORA_DIO0_PIN", "FLOW_PULSE_PIN", "ACS712_PIN"},
        "strapping_exceptions": {},
        "vspi": {"LORA_SCK_PIN": 18, "LORA_MISO_PIN": 19, "LORA_MOSI_PIN": 23, "LORA_SS_PIN": 5},
        "fixed": {"INA219_SDA_PIN": 21, "INA219_SCL_PIN": 22},
    },
}


def defines(path):
    out = {}
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = re.match(r"\s*#define\s+(\w+)\s+(0x[0-9A-Fa-f]+|\d+)\b", line)
            if m:
                out[m.group(1)] = int(m.group(2), 0)
    return out


def read(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


def make_case(node, spec):
    class PinMap(unittest.TestCase):
        @classmethod
        def setUpClass(cls):
            cls.pins = defines(os.path.join(ROOT, node, "pins.h"))
            cls.doc = read(os.path.join(ROOT, "docs", spec["doc"]))

        def test_every_expected_pin_is_defined(self):
            for name in spec["pins"]:
                self.assertIn(name, self.pins, name + " missing from pins.h")

        def test_no_gpio_is_used_twice(self):
            seen = {}
            for name in spec["pins"]:
                seen.setdefault(self.pins[name], []).append(name)
            dup = {g: n for g, n in seen.items() if len(n) > 1}
            self.assertEqual(dup, {}, "GPIO used by more than one signal: %s" % dup)

        def test_no_flash_or_console_pins(self):
            for name in spec["pins"]:
                g = self.pins[name]
                self.assertNotIn(g, FLASH, "%s on flash GPIO %d" % (name, g))
                self.assertNotIn(g, USB_UART, "%s on console GPIO %d" % (name, g))

        def test_strapping_pins_only_as_named_exceptions(self):
            for name in spec["pins"]:
                g = self.pins[name]
                if g in STRAPPING:
                    self.assertEqual(spec["strapping_exceptions"].get(name), g,
                                     "%s on strapping GPIO %d without a documented exception" % (name, g))

        def test_documented_exceptions_are_explained_in_the_wiring_page(self):
            for name, g in spec["strapping_exceptions"].items():
                self.assertIn("known exception", self.doc.lower(), "exception for %s is not explained" % name)
                self.assertIn("GPIO %d" % g, self.doc)

        def test_input_only_pins_carry_only_inputs(self):
            for name in spec["pins"]:
                if self.pins[name] in INPUT_ONLY:
                    self.assertIn(name, spec["inputs"], "%s is an output on input-only GPIO %d" % (name, self.pins[name]))

        def test_all_pins_exist_on_a_wroom32(self):
            for name in spec["pins"]:
                g = self.pins[name]
                self.assertIn(g, set(range(0, 40)) - NOT_ON_MODULE, "%s = %d is not a GPIO of the module" % (name, g))

        def test_lora_uses_the_native_vspi_pins(self):
            for name, g in spec["vspi"].items():
                self.assertEqual(self.pins[name], g, name)

        def test_fixed_function_pins(self):
            for name, g in spec["fixed"].items():
                self.assertEqual(self.pins[name], g, name)

        def test_every_pin_number_appears_in_the_wiring_table(self):
            table = self.doc.split("## 1. Final pin map")[1].split("\n## 2.")[0]
            for name in spec["pins"]:
                g = self.pins[name]
                self.assertRegex(table, r"\*\*%d\*\*" % g, "GPIO %d (%s) is not in the wiring table" % (g, name))

    PinMap.__name__ = "PinMap_" + node
    PinMap.__qualname__ = PinMap.__name__
    return PinMap


for _node, _spec in NODES.items():
    globals()["PinMap_" + _node] = make_case(_node, _spec)

if __name__ == "__main__":
    unittest.main()
