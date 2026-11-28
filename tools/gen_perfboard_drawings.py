#!/usr/bin/env python3
"""Generate the Node B (PRAGYA) perfboard drawings as SVG from one data model.

    python tools/gen_perfboard_drawings.py            # writes docs/drawings/*.svg, prints the wiring check

Every sheet is drawn from the same tables below (module footprints, pin positions, heights, nets), so the
drawings can not disagree with each other. The wiring check reports a wire passing too close to a pad of
another net, two different nets running side by side, and wires outside the board.

Coordinates: millimetres, origin at the top-left corner of the perfboard seen from the COMPONENT side,
x to the right, y downwards. The solder-side view is the same data mirrored left to right.
Module sizes are typical for the boards named; confirm them against the parts in hand (TO CONFIRM).
"""
import math
import os
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
OUT = os.path.join(ROOT, "docs", "drawings")
BW, BH = 100.0, 150.0          # perfboard
PITCH = 2.54
BOARD_T = 1.6                  # perfboard thickness
STANDOFF = 8.0
K = 1.75                       # scale of the board views (1.75 : 1)
DATE = "2026-11-28"
REV = "R2: five-LED harness"

# ───────────────────────────────────────── data model ─────────────────────────────────────────
# name: (x, y, w, h, height above the board, fill, label, migration step)
MOD = {
    "PCA":   (6, 6, 62.5, 25.4, 18.6, "#bbdefb", "PCA9685 (I2C-1, 0x40)", 4),
    "LORA":  (74, 6, 22, 19, 15.0, "#ffcdd2", "Ra-02 LoRa SX1278", 6),
    "ESP":   (44, 62, 52, 28.3, 14.0, "#c8e6c9", "ESP32 DevKit (30-pin)", 2),
    "RTC":   (6, 56, 22, 38, 15.1, "#fff9c4", "DS3231 + EEPROM", 3),
    "SD":    (6, 98, 42, 24, 12.1, "#d1c4e9", "micro-SD module", 5),
    "U1":    (8, 128, 43, 20, 14.0, "#ffe0b2", "U1 buck 12.8 V -> 5.1 V", 1),
    "U2":    (76, 100, 17, 11, 8.0, "#ffe0b2", "U2 buck 5 V -> 3.3 V", 1),
    "F1":    (62, 136, 24, 10, 12.0, "#eeeeee", "F1 2 A fuse", 1),
    "J1":    (88, 136, 10.2, 8, 10.0, "#eeeeee", "J1 BATT", 1),
    "J2":    (32, 64, 5.75, 10.2, 6.0, "#eeeeee", "J2 BMP", 3),
    "J3":    (32, 80, 5.75, 10.2, 6.0, "#eeeeee", "J3 RAIN", 4),
    "J4":    (6, 46, 16.5, 3.4, 8.5, "#eeeeee", "J4 LEDs", 4),
    "J5":    (24, 46, 10.16, 5.75, 6.0, "#eeeeee", "J5 HMI", 7),
    "J10":   (54, 96, 12.7, 2.54, 8.5, "#f5f5f5", "J10 spare", 0),
    "D1":    (52, 140, 9.5, 5.3, 6.0, "#e0e0e0", "D1", 1),
    "TVS1":  (63, 129, 5, 3.6, 2.5, "#e0e0e0", "TVS1", 1),
    "TVS2":  (50, 116, 5, 3.6, 2.5, "#e0e0e0", "TVS2", 1),
    "D2":    (88, 94, 2.7, 5, 3.0, "#e0e0e0", "D2", 2),
    "D3":    (41.45, 74, 2.7, 6, 3.0, "#e0e0e0", "D3", 7),
}
# circular parts: name: (cx, cy, r, height, fill, label, step)
CIRC = {
    "C1": (57, 131, 5.0, 16.0, "#b2dfdb", "C1", 1),
    "C2": (94.5, 96.5, 3.15, 12.0, "#b2dfdb", "C2", 2),
    "C3": (72, 29.5, 2.5, 8.0, "#b2dfdb", "C3", 6),
}
HOLES = [(4, 4), (96, 4), (4, 146), (96, 146)]
TP = {"TP1": (64, 147.0), "TP2": (54.0, 112.0), "TP3": (96.8, 113.0), "TP4": (3.5, 100.0)}

NETCOL = {
    "GND": "#212121", "V12": "#8b0000", "V5": "#d32f2f", "V33": "#ef6c00",
    "VSPI": "#1565c0", "HSPI": "#2e7d32", "I2C0": "#b38600", "I2C1": "#7b1fa2",
    "UART": "#6d4c41", "LED": "#757575", "DIO": "#00838f",
}
NETGROUP = {
    "GND": "GND", "V12A": "V12", "V12B": "V12", "V12C": "V12", "V5": "V5", "V5VIN": "V5", "V5VSYS": "V5",
    "V33": "V33", "MOSI": "VSPI", "MISO": "VSPI", "SCK": "VSPI", "NSS": "VSPI", "RST": "VSPI", "DIO0": "DIO",
    "SDA0": "I2C0", "SCL0": "I2C0", "SDA1": "I2C1", "SCL1": "I2C1", "TXD": "UART", "RXD": "UART",
    "SD_CS": "HSPI", "SD_SCK": "HSPI", "SD_MOSI": "HSPI", "SD_MISO": "HSPI",
}
for _k in range(9):
    NETGROUP["CH%d" % _k] = "LED"

PADS = {}            # name -> (x, y, net, label)


def pad(name, x, y, net=None, label=""):
    PADS[name] = (round(x, 3), round(y, 3), net, label)


# ESP32 header: USB end at the right edge; top row y, bottom row y
ESP_X0, ESP_TOP, ESP_BOT = 50.0, 62 + 2.72, 62 + 2.72 + 22.86
TOPROW = ["23", "22", "TX0", "RX0", "21", "19", "18", "5", "17", "16", "4", "2", "15", "GND", "3V3"]
BOTROW = ["EN", "36", "39", "34", "35", "32", "33", "25", "26", "27", "14", "12", "13", "GND", "VIN"]
ESP_NET = {
    "T23": "MOSI", "T22": "SCL0", "T21": "SDA0", "T19": "MISO", "T18": "SCK", "T5": "NSS", "T17": "TXD",
    "T16": "RXD", "T4": "RST", "TGND": "GND", "B35": "DIO0", "B32": "SCL1", "B33": "SDA1", "B26": "SD_MISO",
    "B27": "SD_CS", "B14": "SD_SCK", "B13": "SD_MOSI", "BGND": "GND", "BVIN": "V5VIN",
}
for i, n in enumerate(TOPROW):
    pad("E.T" + n, ESP_X0 + PITCH * i, ESP_TOP, ESP_NET.get("T" + n), n)
for i, n in enumerate(BOTROW):
    pad("E.B" + n, ESP_X0 + PITCH * i, ESP_BOT, ESP_NET.get("B" + n), n)

# LoRa pin block (the eight used pins)
LORA_Y = 23.5
for n, (x, net) in {"GND": (75.5, "GND"), "3V3": (78.04, "V33"), "NSS": (80.58, "NSS"), "MOSI": (83.12, "MOSI"),
                    "MISO": (85.66, "MISO"), "SCK": (88.2, "SCK"), "RST": (90.74, "RST"),
                    "DIO0": (93.28, "DIO0")}.items():
    pad("L." + n, x, LORA_Y, net, n)

# PCA9685: I2C header at the left end, PWM row along the bottom edge
for j, (n, net) in enumerate([("GND", "GND"), ("OE", "GND"), ("SCL", "SCL1"), ("SDA", "SDA1"), ("VCC", "V33"),
                              ("V+", None)]):
    pad("P." + n, 8.0, 9.0 + PITCH * j, net, n)
PWM_Y = 29.0
for k in range(16):
    pad("P.CH%d" % k, 21.27 + PITCH * k, PWM_Y, "CH%d" % k if k < 5 else None, str(k))

# J4 LED harness 1 x 6: channels 0-4 (the PCA9685 sinks each LED's current) + the LEDs' 5 V supply
J4A = 47.27
for c in range(5):
    pad("J4.%d" % c, 7.27 + PITCH * c, J4A, "CH%d" % c, "CH%d" % c)
pad("J4.5", 7.27 + PITCH * 5, J4A, "V5", "5V")
# J5 HMI
J5Y = 48.875
for c, (n, net) in enumerate([("5V", "V5VSYS"), ("GND", "GND"), ("TX", "TXD"), ("RX", "RXD")]):
    pad("J5." + n, 25.27 + PITCH * c, J5Y, net, n)
# RTC pads (right edge of the module)
for n, y, net in [("SCL", 58.5, "SCL0"), ("SDA", 61.04, "SDA0"), ("VCC", 63.58, "V33"), ("GND", 66.12, "GND")]:
    pad("R." + n, 26.5, y, net, n)
# J2 / J3
for n, y, net in [("3V3", 66.0, "V33"), ("GND", 68.54, "GND"), ("SDA", 71.08, "SDA0"), ("SCL", 73.62, "SCL0")]:
    pad("J2." + n, 34.9, y, net, n)
for n, y, net in [("3V3", 82.0, "V33"), ("GND", 84.54, "GND"), ("SDA", 87.08, "SDA1"), ("SCL", 89.62, "SCL1")]:
    pad("J3." + n, 34.9, y, net, n)
# SD module pads
for n, y, net in [("CS", 100.0, "SD_CS"), ("SCK", 102.54, "SD_SCK"), ("MOSI", 105.08, "SD_MOSI"),
                  ("MISO", 107.62, "SD_MISO"), ("VCC", 110.16, "V5"), ("GND", 112.7, "GND")]:
    pad("S." + n, 46.5, y, net, n)
# J10 spare (not wired)
for c, n in enumerate(["36", "39", "25", "3V3", "GND"]):
    pad("J10." + n, 55.27 + PITCH * c, 97.27, None, n)
# power chain
pad("U1.INP", 10.0, 131.0, "V12C", "IN+")
pad("U1.INN", 10.0, 145.5, "GND", "IN-")
pad("U1.OUTP", 49.0, 131.0, "V5", "OUT+")
pad("U1.OUTN", 49.0, 145.5, "GND", "OUT-")
pad("U2.INP", 77.5, 109.0, "V5", "IN+")
pad("U2.INN", 77.5, 103.0, "GND", "IN-")
pad("U2.OUTP", 91.5, 109.0, "V33", "OUT+")
pad("U2.OUTN", 91.5, 103.0, "GND", "OUT-")
pad("J1.P", 90.3, 140.0, "V12A", "+")
pad("J1.N", 95.4, 140.0, "GND", "-")
pad("F1.A", 84.5, 141.0, "V12A", "")
pad("F1.B", 63.5, 141.0, "V12B", "")
pad("D1.A", 60.7, 142.65, "V12B", "A")
pad("D1.K", 52.8, 142.65, "V12C", "K")
pad("C1.P", 54.5, 131.0, "V12C", "+")
pad("C1.N", 59.5, 131.0, "GND", "-")
pad("TVS1.K", 63.5, 130.8, "V12C", "")
pad("TVS1.A", 67.5, 130.8, "GND", "")
pad("TVS2.K", 50.5, 117.8, "V5", "")
pad("TVS2.A", 54.5, 117.8, "GND", "")
pad("D2.A", 89.35, 99.0, "V5", "A")
pad("D2.K", 89.35, 94.0, "V5VIN", "K")
pad("C2.P", 94.5, 94.9, "V5VIN", "+")
pad("C2.N", 94.5, 98.1, "GND", "-")
pad("C3.P", 70.5, 29.5, "V33", "+")
pad("C3.N", 73.5, 29.5, "GND", "-")
pad("D3.A", 42.8, 80.0, "V5", "A")
pad("D3.K", 42.8, 74.0, "V5VSYS", "K")
for n, (x, y) in TP.items():
    net = {"TP1": "V12B", "TP2": "V5", "TP3": "V33", "TP4": "GND"}[n]
    pad(n, x, y, net, n)

# bus x / y positions for ground and the 3.3 V trunk
GL, GR, GB = 1.5, 98.5, 149.0
GLX, GRX, GJ = 9.0, 91.0, 141.5     # bus detours that keep the corner holes free
T33X, T33Y = 96.8, 32.2

WIRES = []          # (net, [(x, y), ...], is_branch)


def P(name):
    return PADS[name][:2]


def W(net, *pts, branch=False):
    out = []
    for p in pts:
        q = P(p) if isinstance(p, str) else (float(p[0]), float(p[1]))
        if not out or (abs(out[-1][0] - q[0]) > 1e-6 or abs(out[-1][1] - q[1]) > 1e-6):
            out.append(q)
    for a, b in zip(out, out[1:]):
        if abs(a[0] - b[0]) > 1e-6 and abs(a[1] - b[1]) > 1e-6:
            raise ValueError("non-orthogonal segment %s -> %s on net %s" % (a, b, net))
    WIRES.append((net, out, branch))


def gnd(pad_name, *via, side=None):
    x, y = P(pad_name)
    s = side or ("L" if x < 50 else "R")
    bx = GL if s == "L" else GR
    W("GND", pad_name, *via, (bx, via[-1][1] if via else y), branch=True)


# --- VSPI to LoRa
W("MOSI", "E.T23", (50.0, 36.0), (83.12, 36.0), "L.MOSI")
W("MISO", "E.T19", (62.7, 38.0), (85.66, 38.0), "L.MISO")
W("SCK", "E.T18", (65.24, 40.0), (88.2, 40.0), "L.SCK")
W("NSS", "E.T5", (67.78, 42.0), (80.58, 42.0), "L.NSS")
W("RST", "E.T4", (75.4, 44.0), (90.74, 44.0), "L.RST")
W("DIO0", "E.B35", (61.43, ESP_BOT), (61.43, 46.0), (93.28, 46.0), "L.DIO0")
# --- UART to the HMI connector
W("TXD", "E.T17", (70.32, 51.0), (30.35, 51.0), "J5.TX")
W("RXD", "E.T16", (72.86, 49.5), (32.89, 49.5), "J5.RX")
# --- I2C-0: RTC and J2
W("SDA0", "E.T21", (60.16, 54.0), (30.0, 54.0), (30.0, 71.08), "J2.SDA")
W("SDA0", (30.0, 61.04), "R.SDA", branch=True)
W("SCL0", "E.T22", (52.54, 52.5), (29.0, 52.5), (29.0, 73.62), (34.9, 73.62))
W("SCL0", (29.0, 58.5), "R.SCL", branch=True)
# --- I2C-1: PCA9685 and J3
W("SDA1", "E.B33", (65.24, 93.0), (40.5, 93.0), (40.5, 55.5), (4.2, 55.5), (4.2, 16.62), "P.SDA")
W("SDA1", (40.5, 87.08), "J3.SDA", branch=True)
W("SCL1", "E.B32", (62.7, 94.5), (41.5, 94.5), (41.5, 57.0), (3.2, 57.0), (3.2, 14.08), "P.SCL")
W("SCL1", (41.5, 89.62), "J3.SCL", branch=True)
# --- HSPI to the SD module
W("SD_CS", "E.B27", (72.86, 100.0), "S.CS")
W("SD_SCK", "E.B14", (75.4, 102.54), "S.SCK")
W("SD_MOSI", "E.B13", (80.48, 105.08), "S.MOSI")
W("SD_MISO", "E.B26", (70.32, 107.62), "S.MISO")
# --- LED channels: PCA9685 PWM row to J4
LED_LANES = [34.0 + 1.0 * k for k in range(5)]
LED_TARGET = ["J4.%d" % i for i in range(5)]
for k in range(5):
    W("CH%d" % k, "P.CH%d" % k, (P("P.CH%d" % k)[0], LED_LANES[k]), (P(LED_TARGET[k])[0], LED_LANES[k]),
      LED_TARGET[k])
# --- 3.3 V distribution (option P2): U2 output -> east -> north -> west
W("V33", "U2.OUTP", (T33X, 109.0), (T33X, T33Y), (5.4, T33Y), (5.4, 19.16), "P.VCC")
W("V33", (78.04, T33Y), "L.3V3", branch=True)
W("V33", (70.5, T33Y), "C3.P", branch=True)
W("V33", (38.0, T33Y), (38.0, 66.0), "J2.3V3", branch=True)
W("V33", (38.0, 63.58), "R.VCC", branch=True)
W("V33", (38.0, 82.0), "J3.3V3", branch=True)
# --- 5 V rail
W("V5", "U1.OUTP", (51.0, 131.0), (51.0, 114.5), (89.35, 114.5), "D2.A")
W("V5", (77.5, 114.5), "U2.INP", branch=True)
W("V5", (51.0, 114.5), (51.0, 110.16), "S.VCC", branch=True)
W("V5", (50.5, 114.5), "TVS2.K", branch=True)
W("V5", (54.0, 114.5), "TP2", branch=True)
W("V5VIN", "D2.K", (89.35, 92.0), (85.56, 92.0), "E.BVIN")
W("V5VIN", (89.35, 92.0), (94.5, 92.0), "C2.P", branch=True)
W("V5", (51.0, 114.5), (42.8, 114.5), (42.8, 80.0), "D3.A", branch=True)
W("V5VSYS", "D3.K", (42.8, 45.0), (25.27, 45.0), "J5.5V")
# LED supply straight from the 5 V rail (before D3, so the Pico's USB can never feed the LEDs)
W("V5", "D3.A", (P("J4.5")[0], 80.0), "J4.5", branch=True)
# --- 12 V protected chain
W("V12A", "J1.P", (90.3, 141.0), "F1.A")
W("V12B", "F1.B", (63.5, 142.65), "D1.A")
W("V12B", (63.5, 142.65), (63.5, 147.0), "TP1", branch=True)
W("V12C", "D1.K", (52.8, 125.5), (10.0, 125.5), "U1.INP")
W("V12C", (52.8, 125.5), (63.5, 125.5), "TVS1.K", branch=True)
W("V12C", (54.5, 125.5), "C1.P", branch=True)
# --- ground buses and spurs
W("GND", (GLX, GB), (GRX, GB))
W("GND", (GL, GJ), (GL, 9.0))
W("GND", (GL, GJ), (GLX, GJ), (GLX, GB))
W("GND", (GR, GJ), (GR, 23.5))
W("GND", (GR, GJ), (GRX, GJ), (GRX, GB))
W("GND", "U1.OUTN", (49.0, GB), branch=True)
W("GND", "U1.INN", (GLX, 145.5), branch=True)
gnd("P.GND", (GL, 9.0))
W("GND", "P.OE", (6.4, P("P.OE")[1]), (6.4, 9.0), branch=True)
W("GND", "L.GND", (75.5, 12.0), (GR, 12.0), branch=True)
W("GND", "C3.N", (73.5, LORA_Y), "L.GND", branch=True)
gnd("E.TGND", (83.02, 60.5), side="R")
W("GND", "E.BGND", (83.02, 89.5), (GR, 89.5), branch=True)
W("GND", "J5.GND", (27.81, 53.2), (GL, 53.2), branch=True)
gnd("R.GND")
gnd("J2.GND")
gnd("J3.GND")
gnd("S.GND")
W("GND", "C2.N", (GR, 98.1), branch=True)
W("GND", "TVS1.A", (67.5, 133.5), (GR, 133.5), branch=True)
W("GND", "C1.N", (59.5, 133.5), (GL, 133.5), branch=True)
W("GND", "J1.N", (95.4, GJ), branch=True)
W("GND", "U2.INN", (77.5, 101.0), (91.5, 101.0), branch=True)
W("GND", "U2.OUTN", (91.5, 101.0), branch=True)
W("GND", (91.5, 101.0), (GR, 101.0), branch=True)
W("GND", "TVS2.A", (54.5, 119.5), (GL, 119.5), branch=True)
W("GND", "TP4", (GL, 100.0), branch=True)
# --- test point 3 on the 3.3 V trunk
W("V33", (T33X, 109.0), "TP3", branch=True)


def seg_list():
    for net, pts, br in WIRES:
        for a, b in zip(pts, pts[1:]):
            yield net, a, b


def dist_point_seg(p, a, b):
    ax, ay = a
    bx, by = b
    px, py = p
    dx, dy = bx - ax, by - ay
    L2 = dx * dx + dy * dy
    t = 0.0 if L2 == 0 else max(0.0, min(1.0, ((px - ax) * dx + (py - ay) * dy) / L2))
    return math.hypot(px - (ax + t * dx), py - (ay + t * dy))


def check():
    warns = []
    endpoints = {}
    for net, pts, br in WIRES:
        endpoints.setdefault(id(pts), (pts[0], pts[-1]))
    for net, a, b in seg_list():
        for x, y in (a, b):
            if not (0.5 <= x <= BW - 0.5 and 0.5 <= y <= BH - 0.5):
                warns.append("outside the board: net %s point (%.1f, %.1f)" % (net, x, y))
        for hx, hy in HOLES:
            if dist_point_seg((hx, hy), a, b) < 3.2:
                warns.append("net %s passes within 3.2 mm of the mounting hole at (%g, %g)" % (net, hx, hy))
        for pname, (px, py, pnet, lab) in PADS.items():
            if pnet == net:
                continue
            if dist_point_seg((px, py), a, b) < 1.0:
                warns.append("net %s passes %.2f mm from pad %s (net %s)" % (net, dist_point_seg((px, py), a, b),
                                                                             pname, pnet))
    segs = list(seg_list())
    for i in range(len(segs)):
        n1, a1, b1 = segs[i]
        for j in range(i + 1, len(segs)):
            n2, a2, b2 = segs[j]
            if n1 == n2:
                continue
            h1 = abs(a1[1] - b1[1]) < 1e-6
            h2 = abs(a2[1] - b2[1]) < 1e-6
            if h1 and h2 and abs(a1[1] - a2[1]) < 0.9:
                lo = max(min(a1[0], b1[0]), min(a2[0], b2[0]))
                hi = min(max(a1[0], b1[0]), max(a2[0], b2[0]))
                if hi - lo > 0.3:
                    warns.append("parallel: %s and %s at y=%.2f / %.2f over %.1f mm" % (n1, n2, a1[1], a2[1], hi - lo))
            if (not h1) and (not h2) and abs(a1[0] - a2[0]) < 0.9:
                lo = max(min(a1[1], b1[1]), min(a2[1], b2[1]))
                hi = min(max(a1[1], b1[1]), max(a2[1], b2[1]))
                if hi - lo > 0.3:
                    warns.append("parallel: %s and %s at x=%.2f / %.2f over %.1f mm" % (n1, n2, a1[0], a2[0], hi - lo))
    # crossings (information only)
    cross = 0
    for i in range(len(segs)):
        n1, a1, b1 = segs[i]
        for j in range(i + 1, len(segs)):
            n2, a2, b2 = segs[j]
            if n1 == n2:
                continue
            h1 = abs(a1[1] - b1[1]) < 1e-6
            h2 = abs(a2[1] - b2[1]) < 1e-6
            if h1 == h2:
                continue
            (ha, hb), (va, vb) = ((a1, b1), (a2, b2)) if h1 else ((a2, b2), (a1, b1))
            if min(ha[0], hb[0]) < va[0] < max(ha[0], hb[0]) and min(va[1], vb[1]) < ha[1] < max(va[1], vb[1]):
                cross += 1
    return warns, cross


# ───────────────────────────────────────── SVG helpers ─────────────────────────────────────────
def f(v):
    return ("%.2f" % v).rstrip("0").rstrip(".")


def esc(s):
    return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


class Sheet:
    def __init__(self, no, title, scale, w=420.0, h=297.0, note=""):
        self.w, self.h, self.no, self.title, self.scale, self.note = w, h, no, title, scale, note
        self.p = []
        self.defs = []

    def add(self, s):
        self.p.append(s)

    def rect(self, x, y, w, h, fill="none", stroke="#000", sw=0.25, rx=0, dash=None, op=None):
        d = ' stroke-dasharray="%s"' % dash if dash else ""
        o = ' fill-opacity="%s"' % op if op is not None else ""
        self.add('<rect x="%s" y="%s" width="%s" height="%s" rx="%s" fill="%s"%s stroke="%s" stroke-width="%s"%s/>'
                 % (f(x), f(y), f(w), f(h), f(rx), fill, o, stroke, f(sw), d))

    def circle(self, cx, cy, r, fill="none", stroke="#000", sw=0.25, dash=None):
        d = ' stroke-dasharray="%s"' % dash if dash else ""
        self.add('<circle cx="%s" cy="%s" r="%s" fill="%s" stroke="%s" stroke-width="%s"%s/>'
                 % (f(cx), f(cy), f(r), fill, stroke, f(sw), d))

    def line(self, x1, y1, x2, y2, stroke="#000", sw=0.25, dash=None, cap="butt"):
        d = ' stroke-dasharray="%s"' % dash if dash else ""
        self.add('<line x1="%s" y1="%s" x2="%s" y2="%s" stroke="%s" stroke-width="%s" stroke-linecap="%s"%s/>'
                 % (f(x1), f(y1), f(x2), f(y2), stroke, f(sw), cap, d))

    def poly(self, pts, stroke="#000", sw=0.25, fill="none", dash=None, join="round", close=False):
        d = ' stroke-dasharray="%s"' % dash if dash else ""
        tag = "polygon" if close else "polyline"
        self.add('<%s points="%s" fill="%s" stroke="%s" stroke-width="%s" stroke-linejoin="%s" stroke-linecap="round"%s/>'
                 % (tag, " ".join("%s,%s" % (f(x), f(y)) for x, y in pts), fill, stroke, f(sw), join, d))

    def text(self, x, y, s, size=2.4, anchor="start", fill="#000", weight="normal", rot=None, style=""):
        r = ' transform="rotate(%s %s %s)"' % (f(rot), f(x), f(y)) if rot else ""
        st = ' font-style="%s"' % style if style else ""
        self.add('<text x="%s" y="%s" font-size="%s" text-anchor="%s" fill="%s" font-weight="%s"%s%s>%s</text>'
                 % (f(x), f(y), f(size), anchor, fill, weight, st, r, esc(s)))

    def svg(self):
        head = ('<svg xmlns="http://www.w3.org/2000/svg" width="%smm" height="%smm" viewBox="0 0 %s %s" '
                'font-family="Arial, Helvetica, sans-serif">' % (f(self.w), f(self.h), f(self.w), f(self.h)))
        body = ['<rect x="0" y="0" width="%s" height="%s" fill="#ffffff"/>' % (f(self.w), f(self.h))]
        if self.defs:
            body.append("<defs>" + "".join(self.defs) + "</defs>")
        body += self.p
        # frame and title block
        tb = []
        tb.append('<rect x="5" y="5" width="%s" height="%s" fill="none" stroke="#000" stroke-width="0.7"/>'
                  % (f(self.w - 10), f(self.h - 10)))
        x0, y0, bw, bh = self.w - 135, self.h - 40, 130, 35
        tb.append('<rect x="%s" y="%s" width="%s" height="%s" fill="#fff" stroke="#000" stroke-width="0.5"/>'
                  % (f(x0), f(y0), f(bw), f(bh)))
        for yy in (y0 + 11, y0 + 23):
            tb.append('<line x1="%s" y1="%s" x2="%s" y2="%s" stroke="#000" stroke-width="0.3"/>'
                      % (f(x0), f(yy), f(x0 + bw), f(yy)))
        tb.append('<line x1="%s" y1="%s" x2="%s" y2="%s" stroke="#000" stroke-width="0.3"/>'
                  % (f(x0 + 85), f(y0 + 23), f(x0 + 85), f(y0 + bh)))
        tb.append('<text x="%s" y="%s" font-size="3.2" font-weight="bold">PRAGYA Node B - perfboard design</text>'
                  % (f(x0 + 3), f(y0 + 6.5)))
        tb.append('<text x="%s" y="%s" font-size="4.6" font-weight="bold">%s  %s</text>'
                  % (f(x0 + 3), f(y0 + 18.5), esc(self.no), esc(self.title)))
        tb.append('<text x="%s" y="%s" font-size="2.6">Scale %s    Units: mm</text>'
                  % (f(x0 + 3), f(y0 + 29), esc(self.scale)))
        tb.append('<text x="%s" y="%s" font-size="2.6">%s   %s</text>'
                  % (f(x0 + 3), f(y0 + 33), DATE, REV))
        tb.append('<text x="%s" y="%s" font-size="2.3">Sizes typical - confirm against parts</text>'
                  % (f(x0 + 88), f(y0 + 29)))
        tb.append('<text x="%s" y="%s" font-size="2.3">Draft for team review</text>'
                  % (f(x0 + 88), f(y0 + 33)))
        return head + "".join(body) + "".join(tb) + "</svg>\n"


class View:
    """Maps board coordinates to sheet coordinates; mirror=True is the solder-side view."""

    def __init__(self, sh, ox, oy, mirror=False, k=1.0):
        self.sh, self.ox, self.oy, self.mirror, self.k = sh, ox, oy, mirror, k

    def X(self, x):
        return self.ox + (BW - x if self.mirror else x) * self.k

    def Y(self, y):
        return self.oy + y * self.k

    def rect(self, x, y, w, h, **kw):
        xs = self.X(x + w) if self.mirror else self.X(x)
        self.sh.rect(xs, self.Y(y), w * self.k, h * self.k, **kw)

    def circle(self, cx, cy, r, **kw):
        self.sh.circle(self.X(cx), self.Y(cy), r * self.k, **kw)

    def line(self, x1, y1, x2, y2, **kw):
        self.sh.line(self.X(x1), self.Y(y1), self.X(x2), self.Y(y2), **kw)

    def poly(self, pts, **kw):
        self.sh.poly([(self.X(x), self.Y(y)) for x, y in pts], **kw)

    def text(self, x, y, s, size=2.2, anchor="start", **kw):
        if self.mirror:
            anchor = {"start": "end", "end": "start", "middle": "middle"}[anchor]
        self.sh.text(self.X(x), self.Y(y), s, size=size, anchor=anchor, **kw)


def board_base(v, title_sides=True):
    sh = v.sh
    pid = "holes%d" % (1 if not v.mirror else 2)
    sh.defs.append('<pattern id="%s" width="%s" height="%s" patternUnits="userSpaceOnUse" x="%s" y="%s">'
                   '<circle cx="%s" cy="%s" r="0.42" fill="#ffffff" stroke="#8d6e3f" stroke-width="0.12"/></pattern>'
                   % (pid, f(PITCH * v.k), f(PITCH * v.k), f(v.ox + (0.0 if not v.mirror else 0.0)), f(v.oy),
                      f(PITCH * v.k / 2), f(PITCH * v.k / 2)))
    v.rect(0, 0, BW, BH, fill="#e6d6a1", stroke="#000", sw=0.5)
    v.rect(0, 0, BW, BH, fill="url(#%s)" % pid, stroke="none")
    for hx, hy in HOLES:
        v.circle(hx, hy, 1.6, fill="#ffffff", stroke="#000", sw=0.3)
        v.circle(hx, hy, 3.0, fill="none", stroke="#555", sw=0.15, dash="0.8 0.6")


def draw_module(v, name, step_colors=None, outline_only=False, show_label=True):
    x, y, w, h, z, fill, label, step = MOD[name]
    if step_colors is not None:
        fill = step_colors.get(step, "#eeeeee")
    if outline_only:
        v.rect(x, y, w, h, fill="none", stroke="#555", sw=0.25, dash="1.2 0.8")
    else:
        v.rect(x, y, w, h, fill=fill, stroke="#222", sw=0.3, op=0.92)


def draw_circ(v, name, step_colors=None, outline_only=False):
    cx, cy, r, z, fill, label, step = CIRC[name]
    if step_colors is not None:
        fill = step_colors.get(step, "#eeeeee")
    if outline_only:
        v.circle(cx, cy, r, fill="none", stroke="#555", sw=0.25, dash="1.2 0.8")
    else:
        v.circle(cx, cy, r, fill=fill, stroke="#222", sw=0.3)


def draw_pads(v, with_labels=True, solder=False, only_used=False):
    for name, (x, y, net, lab) in PADS.items():
        if only_used and net is None:
            continue
        col = NETCOL[NETGROUP[net]] if net else "#9e9e9e"
        v.circle(x, y, 0.95, fill="#f7f1d8" if not solder else "#fff6cc", stroke=col, sw=0.35)


def module_labels(v, step_colors=None):
    L = {
        "PCA": (37.0, 15.0, "PCA9685", "I2C-1 0x40, channels 0-4 = status LEDs"),
        "LORA": (85.0, 12.5, "Ra-02 LoRa", "VSPI, 3.3 V only"),
        "ESP": (70.0, 76.0, "ESP32 DevKit (30-pin)", "USB micro at the right edge  ->"),
        "RTC": (17.0, 78.0, "DS3231 + EEPROM", "I2C-0 0x68 / 0x57"),
        "SD": (27.0, 111.0, "micro-SD module", "HSPI, 5 V, card slot to the left edge"),
        "U1": (29.5, 138.0, "U1 buck 12.8 V -> 5.10 V", "3 A class"),
        "U2": (84.5, 106.0, "U2 buck", "5 V -> 3.3 V"),
        "F1": (74.0, 139.0, "F1 2 A", ""),
        "J1": (93.1, 134.3, "J1 BATT", ""),
        "J2": (35.0, 62.5, "J2 BMP280", ""),
        "J3": (35.0, 78.5, "J3 RAIN", ""),
        "J4": (6.0, 44.5, "J4 LED harness", ""),
        "J5": (24.0, 44.5, "J5 HMI", ""),
        "J10": (54.0, 94.5, "J10 spare", ""),
        "D1": (56.7, 139.0, "D1", ""),
        "TVS1": (65.5, 127.8, "TVS1", ""),
        "TVS2": (52.5, 115.0, "TVS2", ""),
        "D2": (89.35, 92.8, "D2", ""),
        "D3": (42.8, 72.2, "D3", ""),
    }
    for n, (x, y, a, b) in L.items():
        anchor = "middle" if n not in ("J4", "J5", "J10", "J1", "J2", "J3") else "start"
        if n in ("J1",):
            anchor = "middle"
        v.text(x, y, a, size=2.4 if len(a) > 4 else 2.0, anchor=anchor, weight="bold")
        if b:
            v.text(x, y + 3.2, b, size=1.8, anchor=anchor, fill="#333")
    for n, (cx, cy, r, z, fill, label, step) in CIRC.items():
        v.text(cx, cy + 0.7, label, size=1.9, anchor="middle", weight="bold")
    for n, (x, y) in TP.items():
        v.circle(x, y, 1.2, fill="#fff", stroke="#000", sw=0.3)
        v.text(x + 2.0, y + 0.7, n, size=1.8)


def pad_labels(v, solder=False):
    for name, (x, y, net, lab) in PADS.items():
        if not lab or net is None and not name.startswith("J10"):
            continue
        if name.startswith("E."):
            row_top = name[2] == "T"
            v.text(x, y - 1.8 if row_top else y + 3.4, lab, size=1.6, anchor="middle", fill="#222")
        elif name.startswith("L."):
            v.text(x, y + 3.2, lab, size=1.5, anchor="middle")
        elif name.startswith("P.CH") and int(name[4:]) < 9:
            v.text(x, y - 1.6, lab, size=1.4, anchor="middle")
        elif name.startswith("P.") and not name.startswith("P.CH"):
            v.text(x - 1.6, y + 0.6, lab, size=1.4, anchor="end")
        elif name.startswith("J4."):
            pass
        elif name.startswith("S.") or name.startswith("R.") or name.startswith("J2.") or name.startswith("J3."):
            v.text(x + 1.5, y + 0.6, lab, size=1.4)
        elif name.startswith("J5."):
            v.text(x, y + 4.2, lab, size=1.4, anchor="middle")


def dim_h(v, x1, x2, y, label, off=6):
    v.line(x1, y, x2, y, stroke="#0d47a1", sw=0.2)
    v.line(x1, y - 1.5, x1, y + 1.5, stroke="#0d47a1", sw=0.2)
    v.line(x2, y - 1.5, x2, y + 1.5, stroke="#0d47a1", sw=0.2)
    v.text((x1 + x2) / 2, y - 1.0, label, size=2.0, anchor="middle", fill="#0d47a1")


def dim_v(v, x, y1, y2, label):
    v.line(x, y1, x, y2, stroke="#0d47a1", sw=0.2)
    v.line(x - 1.5, y1, x + 1.5, y1, stroke="#0d47a1", sw=0.2)
    v.line(x - 1.5, y2, x + 1.5, y2, stroke="#0d47a1", sw=0.2)
    v.sh.text(v.X(x) - 1.2, v.Y((y1 + y2) / 2), label, size=2.0, anchor="middle", fill="#0d47a1", rot=-90)


def legend_nets(sh, x, y, title="Wire colours (nets)"):
    sh.text(x, y, title, size=3.0, weight="bold")
    items = [("GND", "ground (buses and spurs)"), ("V12", "battery 12.8 V path (J1, F1, D1, U1 input)"),
             ("V5", "5 V rail"), ("V33", "3.3 V peripheral rail (option P2)"), ("VSPI", "VSPI to LoRa"),
             ("DIO", "LoRa DIO0 (GPIO 35)"), ("HSPI", "HSPI to SD card"), ("I2C0", "I2C-0 (GPIO 21, 22)"),
             ("I2C1", "I2C-1 (GPIO 33, 32)"), ("UART", "UART2 to the Pico (GPIO 17, 16)"),
             ("LED", "PCA9685 channels 0-4 to the LED harness")]
    for i, (k, t) in enumerate(items):
        yy = y + 6 + i * 5.2
        sh.line(x, yy - 1, x + 12, yy - 1, stroke=NETCOL[k], sw=1.0 if k in ("GND", "V12", "V5", "V33") else 0.6)
        sh.text(x + 15, yy, t, size=2.4)


# ───────────────────────────────────────── sheets ─────────────────────────────────────────
def sheet_top():
    sh = Sheet("PB-01", "Top view - component side", "1.75 : 1 (see PB-10 for the 1:1 template)")
    v = View(sh, 22, 24, k=K)
    board_base(v)
    sh.text(22, 15, "COMPONENT SIDE (looking down on the board)", size=3.4, weight="bold")
    # zones
    zones = [(0, 0, 100, 34, "#e3f2fd", "ZONE L: PCA9685 (I2C-1) and RF corner"),
             (0, 34, 100, 28, "#f3e5f5", "ZONE S: connectors and wiring channel"),
             (0, 62, 100, 60, "#e8f5e9", "ZONE D: ESP32, RTC, SD"),
             (0, 122, 100, 28, "#ffebee", "ZONE P: power input and regulators")]
    for x, y, w, h, c, t in zones:
        v.rect(x, y, w, h, fill=c, stroke="none", op=0.55)
    # RF keep-out
    v.rect(70, 0, 30, 36, fill="none", stroke="#c62828", sw=0.35, dash="2 1.2")
    v.text(85, 34.2, "RF keep-out: no other wires or parts", size=1.5, anchor="middle", fill="#c62828")
    for n in MOD:
        draw_module(v, n)
    for n in CIRC:
        draw_circ(v, n)
    draw_pads(v)
    module_labels(v)
    pad_labels(v)
    # PCA PWM row label
    v.text(21.0, 26.0, "PWM row (channels 0..8 used)", size=1.6)
    # pin-1 style markers and notes
    v.text(50, 59.6, "top header row (23, 22, TX0, RX0, 21, 19, 18, 5, 17, 16, 4, 2, 15, GND, 3V3)", size=1.5)
    v.text(50, 94.5 - 4.2, "", size=1.5)
    # pigtail
    v.line(96, 15, 99.5, 15, stroke="#c62828", sw=0.8)
    v.text(85, 3.4, "u.FL pigtail to the SMA bulkhead (top wall)", size=1.7, anchor="middle", fill="#c62828")
    # dimensions
    dim_h(v, 0, BW, -4, "100")
    dim_v(v, -4, 0, BH, "150")
    for hx, hy in HOLES:
        pass
    v.text(4, 9.2, "M3 hole", size=1.4)
    dim_h(v, 6, 68.5, 33.5, "62.5") if False else None
    # side panel: legend
    lx = 215
    sh.text(lx, 24, "Notes", size=3.4, weight="bold")
    notes = [
        "Board: double-sided perfboard 100 x 150 mm, 2.54 mm pitch, four M3 holes 4 mm from each corner.",
        "Modules sit in female sockets (ESP32, LoRa, SD, RTC, PCA9685) so any module can be replaced.",
        "ESP32 is drawn with the USB connector at the right edge, the antenna end at the left.",
        "Power zone P is at the bottom, RF corner at the top right: about 100 mm apart.",
        "The 3.3 V buck U2 is the recommended option P2; with option P1 leave U2 out and use the ESP32 3V3 pin.",
        "J10 is a spare header: GPIO 36, 39, 25, 3V3, GND (not wired).",
        "Pin positions of the ESP32 follow the common 30-pin DOIT DevKit; check yours against its silkscreen.",
        "The Pico and the TFT are NOT on this board: they sit on the panel and connect through J5.",
        "The five status LEDs and their resistors are on a small sub-board at the panel, fed through J4.",
    ]
    for i, t in enumerate(notes):
        sh.text(lx, 31 + i * 6.2, "%d. %s" % (i + 1, t), size=2.4)
    sh.text(lx, 31 + len(notes) * 6.2 + 4, "Zones", size=3.0, weight="bold")
    for i, (x, y, w, h, c, t) in enumerate(zones):
        sh.rect(lx, 31 + len(notes) * 6.2 + 8 + i * 7, 8, 4.5, fill=c, stroke="#555", sw=0.2)
        sh.text(lx + 11, 31 + len(notes) * 6.2 + 11.6 + i * 7, t, size=2.4)
    yb = 31 + len(notes) * 6.2 + 8 + 4 * 7 + 6
    sh.text(lx, yb, "Heights above the board (typical)", size=3.0, weight="bold")
    hs = [("PCA9685 with channel headers", 18.6), ("C1 electrolytic", 16.0), ("DS3231 with cell holder", 15.1),
          ("Ra-02 on its socket", 15.0), ("ESP32 DevKit on sockets", 14.0), ("U1 buck module", 14.0),
          ("micro-SD module", 12.1), ("F1 fuse holder", 12.0)]
    for i, (a, b) in enumerate(hs):
        sh.text(lx, yb + 6 + i * 5, a, size=2.4)
        sh.text(lx + 75, yb + 6 + i * 5, "%.1f mm" % b, size=2.4, anchor="end")
    return sh


def sheet_bottom():
    sh = Sheet("PB-02", "Bottom view - solder side, wiring", "1.75 : 1 (mirrored: left-right reversed)")
    v = View(sh, 22, 24, mirror=True, k=K)
    board_base(v)
    sh.text(22, 15, "SOLDER SIDE (flipped left-to-right, as you see it when the board is turned over)", size=3.4,
            weight="bold")
    for n in MOD:
        draw_module(v, n, outline_only=True)
    for n in CIRC:
        draw_circ(v, n, outline_only=True)
    # wires
    for net, pts, br in WIRES:
        g = NETGROUP[net]
        sw = 1.0 if g in ("GND", "V12", "V5", "V33") else 0.55
        v.poly(pts, stroke=NETCOL[g], sw=sw)
    draw_pads(v, solder=True)
    # junction dots at branch starts that are not pads
    padpts = {(round(p[0], 2), round(p[1], 2)) for p in PADS.values() for p in [p[:2]]}
    for net, pts, br in WIRES:
        if br:
            x, y = pts[0]
            if (round(x, 2), round(y, 2)) not in padpts:
                v.circle(x, y, 0.7, fill=NETCOL[NETGROUP[net]], stroke="none")
    # module name tags
    tags = {"PCA": (37, 8.5), "LORA": (85, 4.2), "ESP": (70, 84.5), "RTC": (17, 92), "SD": (27, 120.4),
            "U1": (25, 136), "U2": (84.5, 99), "F1": (74, 144.6), "J1": (93, 148.2), "J4": (14, 44.6),
            "J5": (29, 44.6), "J2": (35, 62.6), "J3": (35, 78.6)}
    for n, (x, y) in tags.items():
        v.text(x, y, MOD[n][6].split(" (")[0], size=1.9, anchor="middle", fill="#555", style="italic")
    pad_labels(v, solder=True)
    v.text(2.5, -2, "", size=2)
    # wire notes
    sh.text(215, 24, "Wiring notes (solder side)", size=3.4, weight="bold")
    nt = [
        "Wires are shown as orthogonal runs of insulated 26-28 AWG wire. Crossings are normal: insulated wire only.",
        "Power paths (red, dark red, orange, black) use 20 AWG solid wire, not solder bridges.",
        "Vertical runs cross a header row between two pads (half-pitch offset), never through a pad.",
        "GND: buses along the left edge (x = 1.5), the right edge (x = 98.5) and the bottom (y = 149), joined around the corner holes. Star point at U1 OUT-.",
        "Every module ground (ESP32, RTC, SD, J2, J3, J4, J5, LoRa, regulators) is drawn as a spur to the nearest bus.",
        "I2C-1 rises along the left edge of the component side (x = 3.2 and 4.2) to the PCA9685 I2C header.",
        "3.3 V trunk runs along y = 32.2 under the PCA9685 PWM row; it feeds LoRa, PCA9685 VCC, RTC, J2 and J3.",
        "VIN is fed through D2 and the 5 V rail through TVS2; the ESP32 3V3 pin is left unconnected with option P2.",
        "Check every run with a multimeter beeper before power (continuity to the pad, no beep to its neighbours).",
    ]
    for i, t in enumerate(nt):
        sh.text(215, 31 + i * 6.2, "%d. %s" % (i + 1, t), size=2.4)
    legend_nets(sh, 215, 100)
    return sh


# ───────────────────────────────── elevations ─────────────────────────────────
def elev_items(front):
    items = []
    for n, (x, y, w, h, z, fill, label, step) in MOD.items():
        if front:
            items.append((y, x, x + w, z, fill, n))
        else:
            items.append((x, BH - (y + h), BH - y, z, fill, n))
    for n, (cx, cy, r, z, fill, label, step) in CIRC.items():
        if front:
            items.append((cy, cx - r, cx + r, z, fill, n))
        else:
            items.append((cx, BH - (cy + r), BH - (cy - r), z, fill, n))
    items.sort()
    return items


def draw_elev(sh, ox, oy, k, front, length, title, left_note, right_note):
    sh.text(ox, oy - 52, title, size=3.6, weight="bold")
    # ground line and standoffs
    base_y = oy + (BOARD_T + STANDOFF) * k
    sh.line(ox - 8, base_y, ox + length * k + 8, base_y, stroke="#000", sw=0.5)
    pos = [4, 96] if front else [BH - 146, BH - 4]
    for pxx in pos:
        sh.rect(ox + (pxx - 3) * k, oy + BOARD_T * k, 6 * k, STANDOFF * k, fill="#bdbdbd", stroke="#000", sw=0.3)
        sh.text(ox + pxx * k, base_y + 5, "M3 standoff 8", size=1.9, anchor="middle")
    sh.rect(ox, oy, length * k, BOARD_T * k, fill="#e6d6a1", stroke="#000", sw=0.4)
    sh.text(ox + length * k / 2, oy + BOARD_T * k + 3.6, "perfboard 1.6", size=1.9, anchor="middle")
    for key, a, b, z, fill, n in elev_items(front):
        sh.rect(ox + a * k, oy - z * k, (b - a) * k, z * k, fill=fill, stroke="#222", sw=0.3, op=0.85)
    labelled = {"PCA", "LORA", "ESP", "RTC", "SD", "U1", "U2", "C1", "F1", "J1", "J4"}
    for key, a, b, z, fill, n in elev_items(front):
        if n in labelled:
            name = MOD[n][6].split(" (")[0].split(" ")[0] if n in MOD else n
            sh.text(ox + (a + b) / 2 * k, oy - z * k - 1.2, "%s %.1f" % (name if n != "ESP" else "ESP32", z), size=1.9,
                    anchor="middle")
    # dimensions
    zt = max(z for _, _, _, z, _, _ in elev_items(front))
    xx = ox + length * k + 14
    sh.line(xx, oy, xx, oy - zt * k, stroke="#0d47a1", sw=0.25)
    sh.line(xx - 1.5, oy, xx + 1.5, oy, stroke="#0d47a1", sw=0.25)
    sh.line(xx - 1.5, oy - zt * k, xx + 1.5, oy - zt * k, stroke="#0d47a1", sw=0.25)
    sh.text(xx + 3, oy - zt * k / 2, "%.1f mm tallest part" % zt, size=2.2, fill="#0d47a1")
    sh.line(xx, oy + BOARD_T * k, xx, base_y, stroke="#0d47a1", sw=0.25)
    sh.text(xx + 3, (oy + BOARD_T * k + base_y) / 2 + 1, "standoff %d" % STANDOFF, size=2.2, fill="#0d47a1")
    sh.text(ox, base_y + 11, left_note, size=2.3)
    sh.text(ox + length * k, base_y + 11, right_note, size=2.3, anchor="end")


def sheet_elev():
    sh = Sheet("PB-03", "Elevations - front and right side", "2 : 1")
    draw_elev(sh, 30, 82, 2.0, True, BW, "FRONT ELEVATION - looking up from the bottom (power) edge", "<- left edge",
              "right edge (USB edge) ->")
    draw_elev(sh, 30, 202, 2.0, False, BH, "RIGHT ELEVATION - looking from the USB edge toward the left",
              "<- bottom edge (power zone)", "top edge (RF corner) ->")
    sh.text(30, 270, "Heights are typical (sockets included). The tallest part is the PCA9685 with its channel headers.", size=2.4)
    sh.text(30, 275, "The ESP32 sits on 8.5 mm female sockets: its USB connector is about 11 mm above the board top.", size=2.4)
    sh.text(30, 280, "Solder tails and wires on the solder side stay below 2 mm, inside the 8 mm standoff gap.", size=2.4)
    return sh


# ───────────────────────────────── enclosure ─────────────────────────────────
EXT_W, EXT_H, WALL, INT_D, FLOOR, LIDT = 126.0, 166.0, 3.0, 55.0, 3.0, 3.0
BOX_OX, BOX_OY = 13.0, 8.0        # board origin inside the exterior outline


def sheet_enclosure():
    sh = Sheet("PB-04", "Enclosure - plan and section A-A", "1.3 : 1")
    ke = 1.3
    ox, oy = 50, 32
    sh.text(ox, oy - 8, "PLAN (looking at the open base, lid removed)", size=3.4, weight="bold")
    sh.rect(ox, oy, EXT_W * ke, EXT_H * ke, fill="#f5f5f5", stroke="#000", sw=0.6)
    sh.rect(ox + WALL * ke, oy + WALL * ke, (EXT_W - 2 * WALL) * ke, (EXT_H - 2 * WALL) * ke, fill="#fff", stroke="#000",
            sw=0.3)

    def P(x, y):
        return ox + (BOX_OX + x) * ke, oy + (BOX_OY + y) * ke

    bx, by = P(0, 0)
    sh.rect(bx, by, BW * ke, BH * ke, fill="#e6d6a1", stroke="#000", sw=0.4, op=0.8)
    for hx, hy in HOLES:
        cx, cy = P(hx, hy)
        sh.circle(cx, cy, 3.0 * ke, fill="#bdbdbd", stroke="#000", sw=0.3)
        sh.circle(cx, cy, 1.6 * ke, fill="#fff", stroke="#000", sw=0.3)
    for n, (x, y, w, h, z, fill, label, step) in MOD.items():
        px, py = P(x, y)
        sh.rect(px, py, w * ke, h * ke, fill=fill, stroke="#222", sw=0.25, op=0.85)
    for n, (cx, cy, r, z, fill, label, step) in CIRC.items():
        px, py = P(cx, cy)
        sh.circle(px, py, r * ke, fill=fill, stroke="#222", sw=0.25)
    for n in ("PCA", "LORA", "ESP", "RTC", "SD", "U1", "U2"):
        x, y, w, h = MOD[n][:4]
        px, py = P(x + w / 2, y + h / 2)
        sh.text(px, py, MOD[n][6].split(" (")[0].split(" ")[0] if n != "ESP" else "ESP32", size=2.4, anchor="middle",
                weight="bold")
    # openings in the walls
    def hole_top(xb, label, r=3.4, col="#c62828"):
        cx = ox + (BOX_OX + xb) * ke
        sh.circle(cx, oy + WALL * ke / 2, r * ke / 1.4, fill="#fff", stroke=col, sw=0.5)
        sh.line(cx, oy - 2, cx, oy - 8, stroke=col, sw=0.3)
        sh.text(cx, oy - 9.5, label, size=2.2, anchor="middle", fill=col)

    hole_top(92, "SMA bulkhead (antenna)")
    # USB on the right wall
    uy = oy + (BOX_OY + 62 + 14.15) * ke
    sh.rect(ox + (EXT_W - WALL) * ke, uy - 4 * ke, WALL * ke, 8 * ke, fill="#fff", stroke="#c62828", sw=0.5)
    sh.line(ox + EXT_W * ke, uy, ox + EXT_W * ke + 10, uy, stroke="#c62828", sw=0.3)
    sh.text(ox + EXT_W * ke + 11, uy + 0.8, "USB access (sealed cap)", size=2.2, fill="#c62828")
    # SD hatch on the left wall
    sy1 = oy + (BOX_OY + 98) * ke
    sh.rect(ox, sy1, WALL * ke, 24 * ke, fill="#fff", stroke="#c62828", sw=0.5)
    sh.line(ox, sy1 + 12 * ke, ox - 10, sy1 + 12 * ke, stroke="#c62828", sw=0.3)
    sh.text(ox - 11, sy1 + 12 * ke + 0.8, "SD service hatch (gasketed)", size=2.2, anchor="end", fill="#c62828")
    # glands and vent on the bottom wall
    for xb, lab in [(30, "gland: BMP280 cable"), (55, "gland: rain gauge bucket cable"), (98, "gland: battery cable")]:
        cx = ox + (BOX_OX + xb) * ke
        cy = oy + EXT_H * ke - WALL * ke / 2
        sh.circle(cx, cy, 3.6 * ke / 1.4, fill="#fff", stroke="#c62828", sw=0.5)
        sh.line(cx, oy + EXT_H * ke, cx, oy + EXT_H * ke + 6 + (xb % 3) * 3, stroke="#c62828", sw=0.3)
        sh.text(cx, oy + EXT_H * ke + 9 + (xb % 3) * 3, lab, size=2.1, anchor="middle", fill="#c62828")
    vx = ox + (BOX_OX + 76) * ke
    sh.circle(vx, oy + EXT_H * ke - WALL * ke / 2, 2.6 * ke / 1.4, fill="#fff", stroke="#2e7d32", sw=0.5)
    sh.text(vx, oy + EXT_H * ke + 24, "breathable vent", size=2.1, anchor="middle", fill="#2e7d32")
    sh.line(vx, oy + EXT_H * ke, vx, oy + EXT_H * ke + 21, stroke="#2e7d32", sw=0.3)
    # lid features, drawn dashed (they are on the lid, 55 mm above the floor)
    tx, ty = ox + (WALL + 17) * ke, oy + (WALL + 40) * ke
    sh.rect(tx, ty, 86 * ke, 50 * ke, fill="none", stroke="#1565c0", sw=0.5, dash="3 2")
    sh.text(tx + 43 * ke, ty + 25 * ke, "lid: TFT 86 x 50 (window 60 x 46)", size=2.3, anchor="middle", fill="#1565c0")
    sh.text(tx + 43 * ke, ty + 29 * ke, "Pico 2W behind it", size=2.3, anchor="middle", fill="#1565c0")
    for i, xx in enumerate((38, 63, 88)):
        sh.circle(ox + (WALL + xx) * ke, oy + (WALL + 125) * ke, 2.5 * ke, fill="none", stroke="#1565c0", sw=0.5,
                  dash="3 2")
    sh.text(ox + (WALL + 63) * ke, oy + (WALL + 132) * ke, "lid: 5 LED light pipes", size=2.3, anchor="middle",
            fill="#1565c0")
    sh.text(ox, oy + EXT_H * ke + 34, "Red = wall openings, blue dashed = lid parts, green = vent.", size=2.3)
    sh.text(ox, oy + EXT_H * ke + 39, "Exterior 126 x 166 mm, wall 3 mm, interior 120 x 160 x 55 mm; board offset 10 mm in x, 5 mm in y.",
            size=2.3)

    # ---- section A-A
    sx, sy = 250, 32
    sh.text(sx, sy - 8, "SECTION A-A through the ESP32 (board y = 76)", size=3.4, weight="bold")
    H = FLOOR + INT_D + LIDT
    ybase = sy + 150            # sheet y of z = 0

    def SX(x):
        return sx + x * ke

    def SZ(z):
        return ybase - z * ke * 1.0

    # floor, walls, lid
    sh.rect(SX(0), SZ(FLOOR), EXT_W * ke, FLOOR * ke, fill="#cfd8dc", stroke="#000", sw=0.4)
    sh.rect(SX(0), SZ(H - LIDT), WALL * ke, (H - LIDT - FLOOR) * ke, fill="#cfd8dc", stroke="#000", sw=0.4)
    sh.rect(SX(EXT_W - WALL), SZ(H - LIDT), WALL * ke, (H - LIDT - FLOOR) * ke, fill="#cfd8dc", stroke="#000", sw=0.4)
    sh.rect(SX(0), SZ(H), EXT_W * ke, LIDT * ke, fill="#cfd8dc", stroke="#000", sw=0.4)
    # USB opening in the right wall
    zb = FLOOR + STANDOFF + BOARD_T
    sh.rect(SX(EXT_W - WALL), SZ(zb + 14.5), WALL * ke, 8 * ke, fill="#fff", stroke="#c62828", sw=0.5)
    sh.text(SX(EXT_W - WALL) - 2, SZ(zb + 10.5), "USB opening", size=2.1, anchor="end", fill="#c62828")
    # board
    sh.rect(SX(BOX_OX), SZ(zb), BW * ke, BOARD_T * ke, fill="#e6d6a1", stroke="#000", sw=0.4)
    for hx in (4, 96):
        sh.rect(SX(BOX_OX + hx - 3), SZ(zb - BOARD_T), 6 * ke, STANDOFF * ke, fill="none", stroke="#555", sw=0.3,
                dash="1.5 1")
    sh.text(SX(BOX_OX + 4), SZ(FLOOR) + 4, "standoff (behind the cut)", size=1.9)
    # parts cut at y = 76
    def part(x0, x1, z0, z1, fill, label=None):
        sh.rect(SX(BOX_OX + x0), SZ(zb + z1), (x1 - x0) * ke, (z1 - z0) * ke, fill=fill, stroke="#222", sw=0.35, op=0.9)
        if label:
            sh.text(SX(BOX_OX + (x0 + x1) / 2), SZ(zb + z1) - 1.5, label, size=2.0, anchor="middle")

    part(6, 28, 8.5, 10.1, "#fff59d")
    part(10, 20, 10.1, 15.1, "#fff59d", "DS3231 cell holder")
    part(44, 96, 8.5, 10.1, "#a5d6a7")
    part(48, 76, 10.1, 14.0, "#a5d6a7", "ESP32 shield")
    part(41.45, 44.15, 0, 3.0, "#bdbdbd", "D3")
    sh.text(SX(BOX_OX + 70), SZ(zb + 8.5) + 6, "female sockets 8.5 mm (behind the cut)", size=1.9)
    # lid parts hanging down (beyond), dashed
    sh.rect(SX(WALL + 17), SZ(H - LIDT), 86 * ke, 12 * ke, fill="none", stroke="#1565c0", sw=0.5, dash="3 2")
    sh.text(SX(WALL + 60), SZ(H - LIDT) + 8, "TFT and Pico on the lid (about 12 mm deep)", size=2.1, anchor="middle",
            fill="#1565c0")
    # dimensions
    dxx = SX(EXT_W) + 22
    sh.line(dxx, SZ(FLOOR), dxx, SZ(H - LIDT), stroke="#0d47a1", sw=0.25)
    sh.line(dxx - 1.5, SZ(FLOOR), dxx + 1.5, SZ(FLOOR), stroke="#0d47a1", sw=0.25)
    sh.line(dxx - 1.5, SZ(H - LIDT), dxx + 1.5, SZ(H - LIDT), stroke="#0d47a1", sw=0.25)
    sh.text(dxx + 3, SZ(FLOOR + INT_D / 2), "interior 55", size=2.2, fill="#0d47a1")
    clr = (FLOOR + INT_D) - (zb + 14.0)
    sh.line(dxx - 10, SZ(zb + 14.0), dxx - 10, SZ(FLOOR + INT_D), stroke="#0d47a1", sw=0.25)
    sh.text(dxx - 8, SZ(zb + 14.0 + clr / 2), "%.1f mm free above the ESP32" % clr, size=2.0, fill="#0d47a1")
    sh.text(sx, ybase + 12, "Tallest part on the board is the PCA9685 (18.6 mm): clearance to the lid is %.1f mm."
            % ((FLOOR + INT_D) - (zb + 18.6)), size=2.3)
    sh.text(sx, ybase + 17, "TFT and Pico hang 12 mm from the lid: they clear the tallest part by %.1f mm."
            % ((FLOOR + INT_D - 12) - (zb + 18.6)), size=2.3)
    return sh


# ───────────────────────────────── exploded isometric ─────────────────────────────────
C30, S30 = math.cos(math.radians(30)), 0.5


def iso(x, y, z, x0, y0, k):
    return x0 + (x - y) * C30 * k, y0 + (x + y) * S30 * k - z * k


def box_iso(sh, x0, y0, k, x, y, z, w, d, h, fill, stroke="#222", sw=0.25, dash=None, op=1.0, labels=True):
    A = lambda a, b, c: iso(a, b, c, x0, y0, k)
    top = [A(x, y, z + h), A(x + w, y, z + h), A(x + w, y + d, z + h), A(x, y + d, z + h)]
    east = [A(x + w, y, z), A(x + w, y + d, z), A(x + w, y + d, z + h), A(x + w, y, z + h)]
    south = [A(x, y + d, z), A(x + w, y + d, z), A(x + w, y + d, z + h), A(x, y + d, z + h)]
    def shade(c, f):
        c = c.lstrip("#")
        r, g, b = int(c[0:2], 16), int(c[2:4], 16), int(c[4:6], 16)
        return "#%02x%02x%02x" % (int(r * f), int(g * f), int(b * f))
    for pts, f in ((south, 0.78), (east, 0.62), (top, 1.0)):
        sh.poly(pts, stroke=stroke, sw=sw, fill=shade(fill, f), close=True, dash=dash)


def sheet_iso():
    sh = Sheet("PB-05", "Exploded view (isometric)", "about 0.6 : 1")
    k = 0.62
    X0, Y0 = 205, 152
    lift_board, lift_lid = 26.0, 130.0
    box_iso(sh, X0, Y0, k, 0, 0, 0, EXT_W, EXT_H, FLOOR, "#cfd8dc")
    for (x, y, w, d) in [(0, 0, EXT_W, WALL), (0, 0, WALL, EXT_H), (EXT_W - WALL, 0, WALL, EXT_H),
                         (0, EXT_H - WALL, EXT_W, WALL)]:
        box_iso(sh, X0, Y0, k, x, y, FLOOR, w, d, 14, "#b0bec5")
    for hx, hy in HOLES:
        box_iso(sh, X0, Y0, k, BOX_OX + hx - 2.5, BOX_OY + hy - 2.5, FLOOR, 5, 5, STANDOFF + lift_board, "#9e9e9e")
    zb = FLOOR + STANDOFF + lift_board
    box_iso(sh, X0, Y0, k, BOX_OX, BOX_OY, zb, BW, BH, BOARD_T, "#e6d6a1")
    parts = []
    for n, (x, y, w, h, z, fill, label, step) in MOD.items():
        parts.append((x + y + w + h, n, x, y, w, h, z, fill))
    for n, (cx, cy, r, z, fill, label, step) in CIRC.items():
        parts.append((cx + cy + 2 * r, n, cx - r, cy - r, 2 * r, 2 * r, z, fill))
    parts.sort()
    for _, n, x, y, w, h, z, fill in parts:
        box_iso(sh, X0, Y0, k, BOX_OX + x, BOX_OY + y, zb + BOARD_T, w, h, z, fill)
    zl = FLOOR + INT_D + lift_lid
    box_iso(sh, X0, Y0, k, 0, 0, zl, EXT_W, EXT_H, LIDT, "#eceff1")
    box_iso(sh, X0, Y0, k, WALL + 17, WALL + 40, zl - 12, 86, 50, 12, "#90caf9")
    box_iso(sh, X0, Y0, k, WALL + 22, WALL + 106, zl - 6, 40, 20, 6, "#ffe082")

    def P(x, y, z):
        return iso(x, y, z, X0, Y0, k)

    left, right = [], []
    top = zb + BOARD_T
    right.append(("LID 3 mm: gasket groove, TFT window, 3 light pipes", P(EXT_W - 8, 8, zl + LIDT)))
    right.append(("TFT 3.5 in + Pico 2W (hang from the lid)", P(WALL + 60, WALL + 65, zl - 12)))
    right.append(("Ra-02 LoRa (u.FL pigtail to the wall)", P(BOX_OX + 85, BOX_OY + 15, top + 15)))
    right.append(("ESP32 DevKit on sockets", P(BOX_OX + 70, BOX_OY + 76, top + 14)))
    right.append(("J1 battery input, F1 fuse", P(BOX_OX + 93, BOX_OY + 140, top + 10)))
    left.append(("PCA9685 (LED driver)", P(BOX_OX + 37, BOX_OY + 19, top + 18.6)))
    left.append(("DS3231 RTC", P(BOX_OX + 17, BOX_OY + 75, top + 15.1)))
    left.append(("micro-SD module", P(BOX_OX + 27, BOX_OY + 110, top + 12.1)))
    left.append(("U1 buck 12.8 V -> 5.1 V", P(BOX_OX + 30, BOX_OY + 138, top + 14)))
    left.append(("perfboard 100 x 150 on 4 standoffs", P(BOX_OX + 4, BOX_OY + 146, zb + BOARD_T)))
    left.append(("BASE 126 x 166 x 58, ASA or PETG", P(10, EXT_H - 10, FLOOR + 14)))

    def place(items, xcol, anchor):
        items = sorted(items, key=lambda it: it[1][1])
        last = -1e9
        for text, (px, py) in items:
            yl = max(py, last + 8)
            last = yl
            sh.line(px, py, xcol, yl, stroke="#555", sw=0.2)
            sh.circle(px, py, 0.7, fill="#555", stroke="none")
            sh.text(xcol + (2 if anchor == "start" else -2), yl + 0.9, text, size=2.5, anchor=anchor)

    place(right, 300, "start")
    place(left, 110, "end")
    sh.text(12, 280, "Layers, bottom to top: base, standoffs, perfboard with modules, lid. Separation is exaggerated.", size=2.4)
    sh.text(12, 285, "Part sizes and heights are typical; see PB-03 for the elevations and PB-04 for the wall openings.", size=2.4)
    return sh


# ───────────────────────────────── block and schematic helpers ─────────────────────────────────
def box(sh, x, y, w, h, title, lines=(), fill="#fff", stroke="#222", dash=None, size=2.6, bold=True):
    sh.rect(x, y, w, h, fill=fill, stroke=stroke, sw=0.45, dash=dash, rx=1.2)
    sh.text(x + 2.5, y + 5, title, size=size + 0.4, weight="bold" if bold else "normal")
    for i, t in enumerate(lines):
        sh.text(x + 2.5, y + 10 + i * 4.2, t, size=size - 0.4)


def arrow(sh, pts, col="#222", sw=0.5, label=None, lx=None, ly=None, head=True):
    sh.poly(pts, stroke=col, sw=sw)
    if head:
        (x1, y1), (x2, y2) = pts[-2], pts[-1]
        ang = math.atan2(y2 - y1, x2 - x1)
        for da in (2.6, -2.6):
            sh.line(x2, y2, x2 - 3 * math.cos(ang + math.radians(da * 6)), y2 - 3 * math.sin(ang + math.radians(da * 6)),
                    stroke=col, sw=sw)
    if label:
        sh.text(lx if lx is not None else (pts[0][0] + pts[-1][0]) / 2, ly if ly is not None else (pts[0][1] + pts[-1][1]) / 2 - 1.5,
                label, size=2.2, anchor="middle", fill=col)


def sheet_block():
    sh = Sheet("PB-06", "System block diagram - signals and exposure", "not to scale")
    RED = "#c62828"
    sh.text(12, 14, "Node B (PRAGYA): what talks to what, on which pins, and what is exposed to the weather", size=3.6,
            weight="bold")
    box(sh, 150, 100, 92, 84, "ESP32-WROOM-32 DevKit", ["FreeRTOS: LoRa, decision, environment,", "SD, cloud, health, UART, LED tasks",
                                                       "5 V on VIN (through D2)", "USB at the box wall (sealed cap)"],
        fill="#c8e6c9")
    box(sh, 20, 52, 98, 34, "Ra-02 LoRa SX1278 433 MHz", ["3.3 V only; u.FL -> SMA pigtail", "VSPI: SCK 18, MISO 19, MOSI 23,",
                                                         "NSS 5, RST 4, DIO0 35"], fill="#ffcdd2")
    box(sh, 20, 20, 98, 20, "433 MHz antenna (SMA)", ["outside the box, vertical"], fill="#fff", stroke=RED, dash="3 2")
    arrow(sh, [(69, 40), (69, 52)], col=RED, label="bulkhead", lx=88, ly=47)
    arrow(sh, [(118, 69), (134, 69), (134, 116), (150, 116)], label="VSPI", lx=126, ly=66)
    box(sh, 20, 198, 98, 34, "micro-SD module", ["5 V (own 3.3 V regulator)", "HSPI: SCK 14, MISO 26, MOSI 13, CS 27",
                                                "FAT32 card, SDHC up to 32 GB"], fill="#d1c4e9")
    arrow(sh, [(118, 215), (134, 215), (134, 170), (150, 170)], label="HSPI", lx=126, ly=212)
    box(sh, 20, 100, 98, 84, "Power", ["12.8 V LiFePO4 -> J1 -> F1 2 A ->", "isolator -> D1 -> TVS1 -> C1 ->",
                                       "U1 buck 5.10 V (3 A) -> 5 V rail", "TVS2 clamps the 5 V rail",
                                       "U2 buck -> 3.3 V peripheral rail", "3.3 V feeds LoRa, BMP280, DS3231,",
                                       "PCA9685, rain-gauge board", "single star ground at U1 OUT-"], fill="#ffe0b2")
    arrow(sh, [(118, 140), (150, 140)], col="#d32f2f", sw=0.9, label="5 V -> VIN (D2)", lx=134, ly=137)
    box(sh, 275, 24, 118, 62, "I2C-0 bus: SDA 21, SCL 22", [], fill="#fffde7")
    box(sh, 281, 40, 50, 28, "BMP280 0x76", ["3.3 V only", "remote board or", "in a vented spot"], fill="#fff", stroke=RED, dash="3 2")
    box(sh, 337, 40, 50, 28, "DS3231 + EEPROM", ["0x68 / 0x57", "coin cell inside"], fill="#fff9c4")
    arrow(sh, [(242, 112), (258, 112), (258, 55), (275, 55)], label="J2", lx=252, ly=52)
    box(sh, 275, 98, 118, 50, "Pi Pico 2W + TFT 3.5 in (on the panel)", ["UART2: ESP32 TX 17 -> Pico GP9",
                                                                         "ESP32 RX 16 <- Pico GP8", "5 V on VSYS (through D3)",
                                                                         "touch: IRRIGATE, STOP, STATUS"], fill="#e1f5fe")
    arrow(sh, [(242, 142), (258, 142), (258, 123), (275, 123)], label="J5", lx=252, ly=139)
    box(sh, 275, 160, 118, 84, "I2C-1 bus: SDA 33, SCL 32", [], fill="#f3e5f5")
    box(sh, 281, 176, 50, 26, "PCA9685 0x40", ["VCC 3.3 V, OE to GND"], fill="#bbdefb")
    box(sh, 337, 176, 50, 26, "LED sub-board", ["5 LEDs + 5 resistors", "behind the panel"], fill="#fff")
    box(sh, 281, 210, 50, 26, "SEN0575 0x1D", ["interface board inside"], fill="#fff")
    box(sh, 337, 210, 50, 26, "Rain bucket", ["reed switch, outdoors"], fill="#fff", stroke=RED, dash="3 2")
    arrow(sh, [(242, 175), (258, 175), (258, 189), (275, 189)], label="J3 / J4", lx=253, ly=172)
    arrow(sh, [(331, 189), (337, 189)])
    arrow(sh, [(331, 223), (337, 223)])
    sh.rect(12, 244, 150, 40, fill="#fff", stroke="#555", sw=0.3)
    sh.text(15, 250, "Legend", size=2.8, weight="bold")
    sh.rect(15, 253, 14, 6, fill="#fff", stroke=RED, dash="3 2", sw=0.5)
    sh.text(32, 257.5, "red dashed: direct contact with the weather", size=2.4)
    sh.rect(15, 262, 14, 6, fill="#c8e6c9", stroke="#222", sw=0.4)
    sh.text(32, 266.5, "ESP32 and everything inside the sealed box", size=2.4)
    sh.line(15, 275, 29, 275, stroke="#d32f2f", sw=0.9)
    sh.text(32, 276, "power path", size=2.4)
    return sh


def sym_gnd(sh, x, y):
    sh.line(x, y, x, y + 3, sw=0.4)
    for i, w in enumerate((6, 4, 2)):
        sh.line(x - w / 2, y + 3 + i * 1.4, x + w / 2, y + 3 + i * 1.4, sw=0.4)


def sym_fuse(sh, x, y, label):
    sh.rect(x - 6, y - 2, 12, 4, fill="#fff", stroke="#000", sw=0.4)
    sh.line(x - 6, y, x + 6, y, sw=0.3)
    sh.text(x, y - 4, label, size=2.3, anchor="middle")


def sym_diode(sh, x, y, label):
    sh.poly([(x - 3, y - 3), (x - 3, y + 3), (x + 3, y)], stroke="#000", sw=0.4, fill="#fff", close=True)
    sh.line(x + 3, y - 3, x + 3, y + 3, sw=0.5)
    sh.text(x, y - 5, label, size=2.3, anchor="middle")


def sym_cap(sh, x, y, label, vertical=True):
    if vertical:
        sh.line(x, y, x, y + 2.5, sw=0.4)
        sh.line(x - 3, y + 2.5, x + 3, y + 2.5, sw=0.6)
        sh.line(x - 3, y + 4.5, x + 3, y + 4.5, sw=0.6)
        sh.line(x, y + 4.5, x, y + 7, sw=0.4)
        sh.text(x + 4, y + 4.5, label, size=2.2)


def sym_tvs(sh, x, y, label):
    sh.line(x, y, x, y + 2, sw=0.4)
    sh.poly([(x - 3, y + 2), (x + 3, y + 2), (x, y + 6.5)], stroke="#000", sw=0.4, fill="#fff", close=True)
    sh.line(x - 3, y + 6.5, x + 3, y + 6.5, sw=0.5)
    sh.line(x, y + 6.5, x, y + 9, sw=0.4)
    sh.text(x + 5, y + 5, label, size=2.2)


def node(sh, x, y):
    sh.circle(x, y, 0.9, fill="#000", stroke="none")


def sheet_power():
    sh = Sheet("PB-07", "Power schematic", "not to scale")
    sh.text(12, 14, "Power: from the 12.8 V LiFePO4 battery to every rail on the perfboard", size=3.6, weight="bold")
    y = 90
    GY = 150
    # battery
    sh.rect(16, 70, 40, 40, fill="#fff", stroke="#555", dash="3 2", sw=0.4)
    sh.text(36, 68, "off board", size=2.2, anchor="middle")
    sh.line(30, 85, 30, 95, sw=0.8)
    sh.line(34, 82, 34, 98, sw=0.4)
    sh.text(36, 107, "12.8 V LiFePO4 12 Ah (10-14.6 V)", size=2.0, anchor="middle")
    sh.line(34, y - 3, 50, y - 3, sw=0.6)
    sh.line(30, y + 5, 30, GY, sw=0.6)
    # J1 and chain
    sh.text(66, y - 8, "J1", size=2.3, anchor="middle", weight="bold")
    sh.circle(66, y - 3, 1.2, fill="#fff", stroke="#000", sw=0.4)
    sh.line(50, y - 3, 66, y - 3, sw=0.6)
    sh.line(66, y - 3, 80, y - 3, sw=0.6)
    sym_fuse(sh, 86, y - 3, "F1 2 A")
    sh.line(92, y - 3, 104, y - 3, sw=0.6)
    sh.rect(104, y - 8, 22, 10, fill="#fff", stroke="#555", dash="3 2", sw=0.4)
    sh.text(115, y - 10, "SW1 isolator (panel)", size=2.0, anchor="middle")
    sh.line(106, y - 3, 112, y - 3, sw=0.5)
    sh.line(112, y - 3, 120, y - 6, sw=0.5)
    sh.line(126, y - 3, 140, y - 3, sw=0.6)
    sym_diode(sh, 146, y - 3, "D1 (reverse)")
    sh.line(152, y - 3, 170, y - 3, sw=0.6)
    node(sh, 162, y - 3)
    sh.text(162, y - 12, "12 V protected", size=2.2, anchor="middle")
    sh.line(162, y - 3, 162, y + 8, sw=0.5)
    sym_tvs(sh, 162, y + 8, "")
    sh.text(159, y + 13, "TVS1 15 V", size=2.2, anchor="end")
    sh.line(162, y + 17, 162, GY, sw=0.5)
    node(sh, 172, y - 3)
    sh.line(172, y - 3, 172, y + 8, sw=0.5)
    sym_cap(sh, 172, y + 8, "C1 470 uF")
    sh.line(172, y + 15, 172, GY, sw=0.5)
    # U1
    box(sh, 184, y - 20, 40, 34, "U1 buck", ["12.8 V -> 5.10 V", ">= 3 A, in >= 30 V"], fill="#ffe0b2", size=2.4)
    sh.line(170, y - 3, 184, y - 3, sw=0.6)
    sh.line(224, y - 3, 250, y - 3, sw=0.9, stroke="#d32f2f")
    node(sh, 240, y - 3)
    sh.text(246, y - 7, "5 V rail", size=2.4, weight="bold", fill="#d32f2f")
    # 5 V bus
    bx = 262
    sh.line(250, y - 3, bx, y - 3, sw=0.9, stroke="#d32f2f")
    sh.line(bx, 40, bx, 150, sw=0.9, stroke="#d32f2f")
    # branches
    br = [(48, "D2", "ESP32 VIN", "100 uF + 100 nF at VIN"), (68, None, "SD module VCC", "100 nF + 10 uF"),
          (88, "D3", "J5 -> Pico VSYS", "100 uF at the connector"), (108, None, "TVS2 5 V clamp", "across the rail"),
          (128, "U2", "U2 buck 5 V -> 3.3 V", "")]
    for yy, d, lab, note in br:
        sh.line(bx, yy, 280, yy, sw=0.7, stroke="#d32f2f")
        node(sh, bx, yy)
        xx = 280
        if d and d != "U2":
            sym_diode(sh, 288, yy, d)
            sh.line(294, yy, 304, yy, sw=0.7, stroke="#d32f2f")
            xx = 304
        elif d == "U2":
            box(sh, 280, yy - 8, 28, 16, "U2", [], fill="#ffe0b2", size=2.2)
            sh.line(308, yy, 322, yy, sw=0.9, stroke="#ef6c00")
            xx = 322
        sh.text(xx + 3, yy + 0.8, lab, size=2.4, weight="bold")
        if note:
            sh.text(xx + 3, yy + 4.6, note, size=1.9, fill="#444")
    # 3.3 V rail
    sh.line(322, 128, 322, 182, sw=0.9, stroke="#ef6c00")
    node(sh, 322, 128)
    sh.text(326, 134, "3.3 V peripheral rail (option P2)", size=2.4, weight="bold", fill="#ef6c00")
    loads = ["LoRa Ra-02 (120 mA transmit)", "BMP280 (J2)", "DS3231 + EEPROM", "PCA9685 VCC (logic only)", "5 status LEDs (about 50 mA, J4)",
             "rain-gauge interface board (J3)"]
    for i, t in enumerate(loads):
        yy = 142 + i * 8
        sh.line(322, yy, 330, yy, sw=0.6, stroke="#ef6c00")
        sh.text(332, yy + 0.8, t, size=2.2)
    # ground
    sh.line(30, GY, 322, GY, sw=1.0)
    sh.text(34, GY + 5, "GND: one star point at U1 OUT-, buses along the board edges", size=2.4)
    sym_gnd(sh, 30, GY)
    # test points
    for x, t in ((106, "TP1 after F1"), (240, "TP2 5 V"), (290, "TP3 3.3 V")):
        sh.circle(x, 168, 1.4, fill="#fff", stroke="#000", sw=0.4)
        sh.text(x + 3, 168.8, t, size=2.2)
    sh.text(12, 180, "TP4: ground, two on the board (one at each end).", size=2.3)
    # notes
    sh.rect(12, 195, 262, 82, fill="#fff", stroke="#555", sw=0.3)
    sh.text(16, 202, "Notes", size=3.0, weight="bold")
    notes = [
        "1. Main current path (battery to buck input, buck output to the rail): 20 AWG solid wire, not solder bridges.",
        "2. Set U1 to 5.10 V on the bench before anything is plugged in; re-check under load.",
        "3. TVS1: 15 V standoff, about 600 W class. TVS2: 5 V class, so a shorted buck can not put 12 V on the ESP32.",
        "4. D2 and D3 (Schottky) stop USB back-feeding the rail; D1 is the reverse-polarity diode (about 0.4 V drop).",
        "5. Option P1 (no U2): feed LoRa, sensors and PCA9685 from the ESP32 3V3 pin instead; with P2 leave that pin unconnected.",
        "6. Peak budget: 5 V rail about 0.6 to 0.7 A; 12 V side about 0.5 A at the battery. Fuse F1 is 2 A slow-blow.",
        "7. The PCA9685 V+ pin is not used: the LEDs take 5 V through their resistors and the channel pins sink the current.",
        "8. Runtime from the 12 Ah pack: about 73 to 106 h typical, about 35 h worst case (estimate, docs/hardware/node-b-power.md).",
    ]
    for i, t in enumerate(notes):
        sh.text(16, 209 + i * 7.2, t, size=2.4)
    return sh


def sheet_harness():
    sh = Sheet("PB-08", "Connectors and cable harness", "not to scale")
    sh.text(12, 14, "Every cable that leaves the perfboard, with its pins", size=3.6, weight="bold")
    cols = [(12, 20, "Ref"), (32, 70, "Pins and signals"), (102, 100, "Goes to"), (202, 70, "Cable"), (272, 135, "Notes")]
    y = 22
    for x, w, t in cols:
        sh.rect(x, y, w, 8, fill="#e0e0e0", stroke="#000", sw=0.3)
        sh.text(x + 2, y + 5.5, t, size=2.6, weight="bold")
    rows = [
        ("J1", "BATT+, BATT-", "12.8 V battery, through a cable gland and a locking connector", "2 x 1.0 mm2, 0.3-0.5 m",
         "F1 and the isolator are in this path; wire red/black"),
        ("J2", "3V3, GND, SDA (GPIO 21), SCL (GPIO 22)", "BMP280 remote board in a vented shield (or fitted inside)",
         "4-core 26 AWG, up to about 1 m", "I2C-0 shared with the RTC; never coat the sensor opening"),
        ("J3", "3V3, GND, SDA (GPIO 33), SCL (GPIO 32)", "SEN0575 interface board inside the box; the bucket cable (reed switch) "
         "goes to that board through a gland",
         "4-core 26 AWG, 0.2 m inside", "I2C-1 shared with the PCA9685; interface switch set to I2C"),
        ("J4", "5 channel wires (PWM 0..4) + one 5 V wire (1 x 6 strip)", "LED sub-board behind the panel: 5 LEDs, 5 resistors",
         "12-core ribbon, 0.15-0.3 m", "resistors on the sub-board: about 330 ohm red, 220 ohm green and blue"),
        ("J5", "5V (through D3), GND, TX2 (GPIO 17), RX2 (GPIO 16)", "Pico VSYS, GND, GP9 (RX), GP8 (TX) on the panel",
         "4-core 24 AWG, 0.15-0.3 m", "TX goes to the Pico RX; RX comes from the Pico TX"),
        ("J6", "SD: CS 27, SCK 14, MOSI 13, MISO 26, VCC (5 V), GND", "micro-SD module (female sockets on the board)", "on board",
         "card slot toward the left wall; service hatch"),
        ("J7", "LoRa: GND, 3V3, NSS 5, MOSI 23, MISO 19, SCK 18, RST 4, DIO0 35", "Ra-02 module (female sockets)", "on board",
         "u.FL pigtail to the SMA bulkhead (top-right wall)"),
        ("J8", "RTC: SCL 22, SDA 21, VCC (3.3 V), GND", "DS3231 module (female sockets)", "on board", "fit the cell; check the charge circuit"),
        ("J9", "PCA9685: GND, OE (to GND), SCL 32, SDA 33, VCC (3.3 V), V+ (unused)", "PCA9685 breakout (female sockets)", "on board",
         "PWM pins of channels 0..8 go to the driver wiring (J4)"),
        ("J10", "spare: GPIO 36, GPIO 39, GPIO 25, 3V3, GND", "reserved for later use (not wired)", "-", "do not use GPIO 0, 2, 12, 15"),
        ("Ant", "u.FL on the Ra-02 -> SMA female bulkhead", "433 MHz antenna outside the box", "u.FL-to-SMA pigtail, short",
         "never transmit without the antenna fitted"),
    ]
    rh = 16.5
    for i, r in enumerate(rows):
        yy = y + 8 + i * rh
        for (x, w, _), t in zip(cols, r):
            sh.rect(x, yy, w, rh, fill="#fff", stroke="#000", sw=0.25)
            # wrap manually at about 1.9 chars/mm
            maxc = int(w / 1.55)
            words, lines, cur = t.split(), [], ""
            for wd in words:
                if len(cur) + len(wd) + 1 > maxc:
                    lines.append(cur)
                    cur = wd
                else:
                    cur = (cur + " " + wd).strip()
            lines.append(cur)
            for j, ln in enumerate(lines[:3]):
                sh.text(x + 1.8, yy + 4.5 + j * 4.2, ln, size=2.3, weight="bold" if x == 12 else "normal")
    return sh


def sheet_steps():
    sh = Sheet("PB-09", "Migration order - what to move, in which step", "1.75 : 1")
    colors = {0: "#eeeeee", 1: "#ffb74d", 2: "#81c784", 3: "#fff176", 4: "#ce93d8", 5: "#9fa8da", 6: "#ef9a9a",
              7: "#80deea"}
    v = View(sh, 22, 24, k=K)
    board_base(v)
    sh.text(22, 15, "Colour = the step in which that part is built and tested on the perfboard", size=3.4, weight="bold")
    for n in MOD:
        draw_module(v, n, step_colors=colors)
    for n in CIRC:
        draw_circ(v, n, step_colors=colors)
    for n, (x, y, w, h, z, fill, label, step) in MOD.items():
        if step and (w * h > 100):
            v.circle(x + w / 2, y + h / 2 - 5, 3.3, fill="#fff", stroke="#000", sw=0.4)
            v.text(x + w / 2, y + h / 2 - 3.9, str(step), size=3.4, anchor="middle", weight="bold")
    steps = [
        (1, "Power section, nothing attached", "reverse-polarity, 5.10 V no-load, 1 A dummy load 10 min, 10 V and 14.6 V in"),
        (2, "ESP32 on its socket, VIN diode", "boots, boot report, 3V3 measured"),
        (3, "I2C-0: DS3231 and the BMP280 header", "scan shows 0x68, 0x57, 0x76"),
        (4, "I2C-1: PCA9685, rain header, LED harness", "scan 0x40, 0x1D; LED test lights each LED"),
        (5, "SD module (HSPI)", "write and read back a test file"),
        (6, "LoRa Ra-02, antenna fitted first", "radio check; link to Node A or C; RSSI vs breadboard"),
        (7, "Pico + TFT over J5", "display live; three buttons send commands"),
        (8, "Integration: 24 h on the battery", "no reset, no stale task, heap and stack steady"),
        (9, "Coat (masked), install, repeat the checks", "all PASS inside the enclosure"),
    ]
    lx = 215
    sh.text(lx, 24, "Steps and the test that must pass before the next one", size=3.4, weight="bold")
    for i, (n, a, b) in enumerate(steps):
        yy = 34 + i * 17
        sh.rect(lx, yy - 4, 9, 9, fill=colors.get(n, "#fff"), stroke="#000", sw=0.4)
        sh.text(lx + 4.5, yy + 2.4, str(n), size=4, anchor="middle", weight="bold")
        sh.text(lx + 13, yy, a, size=2.9, weight="bold")
        sh.text(lx + 13, yy + 5, b, size=2.4)
    sh.text(lx, 34 + 9 * 17 + 4, "The breadboard stays intact and working until step 8 passes; a failing step is undone by plugging", size=2.4)
    sh.text(lx, 34 + 9 * 17 + 9, "that module back into the breadboard. Grey parts (J10) are spare and not wired.", size=2.4)
    return sh


def sheet_template():
    sh = Sheet("PB-10", "1:1 placement and drilling template", "1 : 1  (print at 100 % on A3)")
    v = View(sh, 30, 24, k=1.0)
    board_base(v)
    sh.text(30, 15, "Print at 100 % scale: lay the perfboard on this sheet to place sockets and connectors", size=3.4,
            weight="bold")
    for n in MOD:
        draw_module(v, n, outline_only=True)
    for n in CIRC:
        draw_circ(v, n, outline_only=True)
    for n, (x, y, w, h, z, fill, label, step) in MOD.items():
        if n in ("D1", "D2", "D3", "TVS1", "TVS2"):
            continue
        short = label.split(" (")[0]
        v.text(x + 1.2, y + h - 1.2 if h < 8 else y + 4.5, short, size=2.1, weight="bold")
    draw_pads(v, only_used=True)
    for hx, hy in HOLES:
        v.line(hx - 4, hy, hx + 4, hy, stroke="#000", sw=0.2)
        v.line(hx, hy - 4, hx, hy + 4, stroke="#000", sw=0.2)
    sh.text(150, 24, "How to use", size=3.4, weight="bold")
    for i, t in enumerate([
        "1. Print this sheet at 100 % (no fit-to-page). Check that the board outline measures 100 x 150 mm.",
        "2. Lay a perfboard of that size on the board outline; match the 2.54 mm hole grid to the printed grid.",
        "3. Put the module sockets and connectors on their dashed outlines before soldering.",
        "4. Mark the four M3 holes at the crosses (4 mm from each corner).",
        "5. If a real module differs from its outline, change it in tools/gen_perfboard_drawings.py and regenerate.",
    ]):
        sh.text(150, 32 + i * 6.5, t, size=2.5)
    return sh


def write(sh, fname):
    os.makedirs(OUT, exist_ok=True)
    with open(os.path.join(OUT, fname), "w", encoding="utf-8", newline="\n") as fh:
        fh.write(sh.svg())


SHEETS = []


def main():
    warns, cross = check()
    for w in warns:
        print("WARN", w)
    print("wiring check: %d warning(s), %d crossings of insulated wires" % (len(warns), cross))
    for fn, name in [(sheet_top, "PB-01_top_view.svg"), (sheet_bottom, "PB-02_bottom_view.svg"),
                     (sheet_elev, "PB-03_elevations.svg"), (sheet_enclosure, "PB-04_enclosure.svg"),
                     (sheet_iso, "PB-05_exploded_view.svg"), (sheet_block, "PB-06_system_block.svg"),
                     (sheet_power, "PB-07_power_schematic.svg"), (sheet_harness, "PB-08_harness.svg"),
                     (sheet_steps, "PB-09_migration_steps.svg"), (sheet_template, "PB-10_template_1to1.svg")]:
        write(fn(), name)
    print("wrote 10 sheets to", OUT)
    return 1 if warns else 0


if __name__ == "__main__":
    sys.exit(main())
