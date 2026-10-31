"""Guards the Node B <-> Pico UART contract.

    python -I tests/test_uart_contract.py

The Pico decodes Node B's packets by byte offset (AgroSmart_PicoHMI/pilink.py) and shows reason codes
by number (hmi_model.py). Both are hand-written MicroPython that can not #include the C++ headers, so a
field added on one side silently shifts every later field on the other. This test builds a probe
from the REAL C++ headers, asks the compiler for every size and offset, and compares them with what
the Python side assumes. It also checks the framing bytes, the command bytes, the XOR checksum and the
reason-code table.
"""
import importlib.util
import os
import re
import subprocess
import sys
import types
import unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
BUILD = os.path.join(ROOT, "tests", "build")
PICO = os.path.join(ROOT, "AgroSmart_PicoHMI")
COMMON = os.path.join(ROOT, "libraries", "AgroSmart_Common", "src")
NODE_B = os.path.join(ROOT, "AgroSmart_NodeB")
STUBS = os.path.join(ROOT, "tests", "stubs")

# MinGW's default struct layout ignores __attribute__((packed)) (it pads like Microsoft's compiler).
# The ESP32 compiler honours it, so the probe must too or it would measure a layout that never ships.
HOST_LAYOUT_FLAGS = ["-mno-ms-bitfields"] if os.name == "nt" else []

SIZES = {"B": 1, "b": 1, "H": 2, "h": 2, "I": 4, "i": 4, "f": 4}


def load_pilink():
    """Import pilink.py on a PC by faking the two MicroPython-only modules it imports."""
    import struct

    machine = types.ModuleType("machine")
    machine.UART = type("UART", (), {"__init__": lambda self, *a, **k: None})
    machine.Pin = lambda *a, **k: None
    sys.modules["ustruct"] = struct
    sys.modules["machine"] = machine
    spec = importlib.util.spec_from_file_location("pilink", os.path.join(PICO, "pilink.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def field_offsets(fmt):
    """Byte offset of every field in a little-endian, unpadded struct format (padding is explicit)."""
    offsets, off = [], 0
    for count, code in re.findall(r"(\d*)([a-zA-Z])", fmt.lstrip("<")):
        n = int(count) if count else 1
        if code == "x":
            off += n
        elif code == "s":
            offsets.append(off)
            off += n
        else:
            for _ in range(n):
                offsets.append(off)
                off += SIZES[code]
    return offsets


def read(*parts):
    with open(os.path.join(*parts), encoding="utf-8") as f:
        return f.read()


def c_member(name):
    """pilink names array elements task_stack_min_3; in C that is task_stack_min[3]."""
    m = re.match(r"^(.*)_(\d+)$", name)
    return "%s[%s]" % (m.group(1), m.group(2)) if m else name


class UartContract(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.pl = load_pilink()
        structs = {
            "SystemHealthState": (cls.pl._HEALTH_FMT, cls.pl._HEALTH_FIELDS, cls.pl.HEALTH_STRUCT_SIZE),
            "MasterSensorRecord": (cls.pl._SENSOR_FMT, cls.pl._SENSOR_FIELDS, cls.pl.SENSOR_STRUCT_SIZE),
            "IrrigationDecision": (cls.pl._DECISION_FMT, cls.pl._DECISION_FIELDS, cls.pl.DECISION_STRUCT_SIZE),
            "FarmProfile": (cls.pl._CONFIG_FMT, cls.pl._CONFIG_FIELDS, cls.pl.CONFIG_STRUCT_SIZE),
        }
        cls.structs = structs
        lines = ['#include <stddef.h>', '#include <stdio.h>', '#include "health_task.h"',
                 '#include "uart_protocol.h"', 'int main() {']
        for sname, (_, fields, _) in structs.items():
            lines.append('printf("size %s %%lu\\n", (unsigned long)sizeof(%s));' % (sname, sname))
            for f in fields:
                lines.append('printf("off %s.%s %%lu\\n", (unsigned long)offsetof(%s, %s));'
                             % (sname, f, sname, c_member(f)))
        for const in ("PKT_START", "PKT_END", "PKT_HEALTH", "PKT_SENSOR", "PKT_DECISION", "PKT_CONFIG",
                      "PILINK_CMD_IRRIGATE_NOW", "PILINK_CMD_EMERGENCY_STOP", "PILINK_CMD_STATUS_REQUEST",
                      "HTASK_COUNT", "HEALTH_QUEUE_COUNT"):
            lines.append('printf("const %s %%d\\n", (int)%s);' % (const, const))
        lines.append("return 0; }")
        os.makedirs(BUILD, exist_ok=True)
        src = os.path.join(BUILD, "uart_contract_probe.cpp")
        exe = os.path.join(BUILD, "uart_contract_probe" + (".exe" if os.name == "nt" else ""))
        with open(src, "w") as f:
            f.write("\n".join(lines))
        cmd = [os.environ.get("CXX", "g++"), "-std=c++14", "-Wall", "-Wextra", "-Werror",
               "-Wno-invalid-offsetof"] + HOST_LAYOUT_FLAGS + ["-I", STUBS, "-I", COMMON, "-I", NODE_B, src, "-o", exe]
        comp = subprocess.run(cmd, capture_output=True, text=True)
        if comp.returncode != 0:
            raise RuntimeError("probe failed to compile:\n" + comp.stdout + comp.stderr)
        out = subprocess.run([exe], capture_output=True, text=True, check=True).stdout
        cls.sizes, cls.offsets, cls.consts = {}, {}, {}
        for line in out.splitlines():
            kind, key, val = line.split()
            {"size": cls.sizes, "off": cls.offsets, "const": cls.consts}[kind][key] = int(val)

    def test_struct_sizes_match(self):
        for sname, (_, _, py_size) in self.structs.items():
            self.assertEqual(self.sizes[sname], py_size, "%s: C++ sizeof vs pilink.py" % sname)

    def test_every_field_offset_matches(self):
        for sname, (fmt, fields, _) in self.structs.items():
            py = field_offsets(fmt)
            self.assertEqual(len(py), len(fields), sname + ": format and field list disagree")
            for field, off in zip(fields, py):
                self.assertEqual(self.offsets["%s.%s" % (sname, field)], off,
                                 "%s.%s offset" % (sname, field))

    def test_framing_and_packet_types(self):
        pl, c = self.pl, self.consts
        self.assertEqual((pl.PKT_START, pl.PKT_END), (c["PKT_START"], c["PKT_END"]))
        self.assertEqual(pl.PKT_HEALTH, c["PKT_HEALTH"])
        self.assertEqual(pl.PKT_SENSOR, c["PKT_SENSOR"])
        self.assertEqual(pl.PKT_DECISION, c["PKT_DECISION"])
        self.assertEqual(pl.PKT_CONFIG, c["PKT_CONFIG"])

    def test_operator_command_bytes(self):
        pl, c = self.pl, self.consts
        self.assertEqual(pl.CMD_IRRIGATE_NOW, c["PILINK_CMD_IRRIGATE_NOW"])
        self.assertEqual(pl.CMD_EMERGENCY_STOP, c["PILINK_CMD_EMERGENCY_STOP"])
        self.assertEqual(pl.CMD_STATUS_REQUEST, c["PILINK_CMD_STATUS_REQUEST"])

    def test_array_lengths(self):
        self.assertEqual(self.pl.HTASK_COUNT, self.consts["HTASK_COUNT"])
        self.assertEqual(self.pl.HEALTH_QUEUE_COUNT, self.consts["HEALTH_QUEUE_COUNT"])

    def test_checksum_is_xor_on_both_sides(self):
        # Node B: crc8() in health_task.cpp XORs the data bytes (checked by reading the source).
        src = read(NODE_B, "health_task.cpp")
        body = re.search(r"static uint8_t crc8\(.*?\n}", src, re.S).group(0)
        self.assertIn("crc ^= data[i]", body)
        self.assertEqual(self.pl.crc8(b"\x01\x02\x04"), 0x07)
        self.assertEqual(self.pl.crc8(b""), 0)

    def test_reason_table_covers_every_decision_reason(self):
        enums = read(COMMON, "enums.h")
        c_codes = {int(v, 16) for v in re.findall(r"REASON_\w+\s*=\s*(0x[0-9A-Fa-f]+)", enums)}
        model_py = read(PICO, "hmi_model.py")
        table = re.search(r"DECISION_REASON_TEXT\s*=\s*\{(.*?)\}", model_py, re.S).group(1)
        py_codes = {int(v, 16) for v in re.findall(r"(0x[0-9A-Fa-f]+)\s*:", table)}
        self.assertEqual(sorted(c_codes - py_codes), [], "reason codes the display can not name")
        self.assertEqual(sorted(py_codes - c_codes), [], "display names a reason the firmware never sends")
        rain = int(re.search(r"^REASON_RAIN_LOCK\s*=\s*(0x[0-9A-Fa-f]+)", model_py, re.M).group(1), 16)
        self.assertEqual(rain, int(re.search(r"REASON_RAIN_LOCK\s*=\s*(0x[0-9A-Fa-f]+)", enums).group(1), 16))


if __name__ == "__main__":
    unittest.main()
