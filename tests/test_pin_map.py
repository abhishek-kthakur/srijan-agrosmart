"""Guards the Node B pin map so a wiring mistake can not be reintroduced by a code edit.

    python -I tests/test_pin_map.py

Checks pins.h (the firmware's map) against hard ESP32-WROOM-32 rules, and against the pin
constants duplicated in the bring-up sketch.
"""
import os
import re
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
PINS_H = os.path.join(ROOT, "AgroSmart_NodeB", "pins.h")
BRINGUP = os.path.join(ROOT, "AgroSmart_BringUp_NodeB", "AgroSmart_BringUp_NodeB.ino")
WIRING_MD = os.path.join(ROOT, "AgroSmart_NodeB", "Notes", "HARDWARE_WIRING.md")

# GPIOs the firmware drives or reads (the I2C addresses and baud rate are not pins).
PIN_NAMES = [
    "LORA_SCK_PIN", "LORA_MISO_PIN", "LORA_MOSI_PIN", "LORA_CS_PIN", "LORA_RST_PIN", "LORA_IRQ_PIN",
    "SD_SCK_PIN", "SD_MISO_PIN", "SD_MOSI_PIN", "SD_CS_PIN",
    "I2C0_SDA_PIN", "I2C0_SCL_PIN", "I2C1_SDA_PIN", "I2C1_SCL_PIN",
    "PILINK_TX_PIN", "PILINK_RX_PIN",
]

INPUT_ONLY = set(range(34, 40))            # GPIO 34-39 have no output driver on the ESP32
STRAPPING = {0, 2, 12, 15}                 # boot-mode / flash-voltage / boot-log pins
FLASH = set(range(6, 12))                  # connected to the SPI flash
USB_UART = {1, 3}                          # console
OUTPUT_PINS_ALLOWED_ON_INPUT_ONLY = set()  # nothing but inputs may sit on 34-39
INPUT_SIGNALS = {"LORA_MISO_PIN", "LORA_IRQ_PIN", "SD_MISO_PIN", "PILINK_RX_PIN"}


def defines(path):
    out = {}
    for line in open(path, encoding="utf-8", errors="replace"):
        m = re.match(r"\s*#define\s+(\w+)\s+(0x[0-9A-Fa-f]+|\d+)\b", line)
        if m:
            out[m.group(1)] = int(m.group(2), 0)
    return out


class PinMap(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.pins = defines(PINS_H)

    def test_every_expected_pin_is_defined(self):
        for name in PIN_NAMES:
            self.assertIn(name, self.pins, name + " missing from pins.h")

    def test_no_gpio_is_used_twice(self):
        seen = {}
        for name in PIN_NAMES:
            seen.setdefault(self.pins[name], []).append(name)
        dup = {g: n for g, n in seen.items() if len(n) > 1}
        self.assertEqual(dup, {}, "GPIO used by more than one signal: %s" % dup)

    def test_no_boot_strapping_flash_or_usb_pins(self):
        for name in PIN_NAMES:
            g = self.pins[name]
            self.assertNotIn(g, STRAPPING, "%s on strapping GPIO %d" % (name, g))
            self.assertNotIn(g, FLASH, "%s on flash GPIO %d" % (name, g))
            self.assertNotIn(g, USB_UART, "%s on console GPIO %d" % (name, g))

    def test_input_only_pins_carry_only_inputs(self):
        for name in PIN_NAMES:
            if self.pins[name] in INPUT_ONLY:
                self.assertIn(name, INPUT_SIGNALS, "%s is an output on input-only GPIO %d" % (name, self.pins[name]))

    def test_all_pins_exist_on_a_wroom32(self):
        valid = set(range(0, 34)) | set(range(34, 40))
        for name in PIN_NAMES:
            g = self.pins[name]
            self.assertIn(g, valid, "%s = %d is not a GPIO" % (name, g))
            self.assertNotIn(g, {20, 24, 28, 29, 30, 31}, "%s = %d does not exist on the module" % (name, g))

    def test_lora_uses_the_native_vspi_pins(self):
        # The firmware never passes pins to SPI.begin() for the radio: it relies on the defaults.
        self.assertEqual((self.pins["LORA_SCK_PIN"], self.pins["LORA_MISO_PIN"],
                          self.pins["LORA_MOSI_PIN"], self.pins["LORA_CS_PIN"]), (18, 19, 23, 5))

    def test_default_i2c_pins_for_bus_zero(self):
        self.assertEqual((self.pins["I2C0_SDA_PIN"], self.pins["I2C0_SCL_PIN"]), (21, 22))

    def test_pico_link_on_the_uart2_default_pins(self):
        self.assertEqual((self.pins["PILINK_TX_PIN"], self.pins["PILINK_RX_PIN"]), (17, 16))

    def test_rain_gauge_has_no_uart_pins_left_over(self):
        self.assertNotIn("RAIN_RX_PIN", self.pins)
        self.assertNotIn("RAIN_TX_PIN", self.pins)
        self.assertEqual(self.pins.get("RAIN_I2C_ADDR"), 0x1D)


class BringUpMirrorsFirmware(unittest.TestCase):
    def test_bringup_sketch_uses_the_same_pins(self):
        fw = defines(PINS_H)
        bu = defines(BRINGUP)
        for name in PIN_NAMES + ["RAIN_I2C_ADDR", "PILINK_BAUD"]:
            self.assertIn(name, bu, name + " missing from the bring-up sketch")
            self.assertEqual(bu[name], fw[name], "%s differs: bring-up %s vs pins.h %s" % (name, bu[name], fw[name]))


class WiringDocumentMatches(unittest.TestCase):
    def test_every_pin_number_appears_in_the_wiring_table(self):
        fw = defines(PINS_H)
        with open(WIRING_MD, encoding="utf-8") as f:
            text = f.read()
        table = text.split("## 1. Final pin map")[1].split("## 2.")[0]
        for name in PIN_NAMES:
            self.assertRegex(table, r"\*\*%d\*\*|\*\*%d\*\* \(" % (fw[name], fw[name]),
                             "GPIO %d (%s) is not in the wiring table" % (fw[name], name))


if __name__ == "__main__":
    unittest.main()
