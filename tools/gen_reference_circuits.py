#!/usr/bin/env python3
"""Generate the SRIJAN reference circuits (module level) from one connection model per node.

    python -I tools/gen_reference_circuits.py           # writes docs/circuits/*.svg and README.md, prints the checks
    python -I tools/gen_reference_circuits.py --check   # checks only, writes nothing (exit 1 on any error)

Each sheet is drawn by the same calls that build its netlist, so the drawing, the net tables and the parts list
can not disagree. The checks:

* every ESP32 pin number is read from the node's pins.h, and every *_PIN macro there must appear on the sheet;
* no pin is left unconnected and no pin sits on two nets; every net has at least two connections;
* no net joins an output that can reach 5 V to a 3.3 V-only pin, and no logic pin is tied to a rail;
* every supply pin sits on a rail whose voltage band is inside the pin's rated range;
* drawing geometry: no dangling wire end, no wire end or pin touching another net, no pin left without a wire
  or label. Junction dots are placed by the same pass.

Coordinates are millimetres on an A3 landscape sheet (420 x 297), origin top-left, y downwards.
"""
import os
import re
import sys
from collections import OrderedDict, defaultdict

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
OUT = os.path.join(ROOT, "docs", "circuits")
DATE = "2026-11-29"
REV = "A"
AUTHOR = "Abhishek Kumar Thakur"
W, H = 420.0, 297.0
PITCH = 5.0          # pin row pitch on module symbols
STUB = 7.5           # pin stub length
HEAD = 14.0          # module header height (first pin row sits at top + HEAD)
TOTAL = 5

COL = {
    "wire": "#1b5e20", "body": "#7a1c1c", "fill": "#fffdf3", "text": "#111111", "dim": "#555555",
    "sig": "#0d47a1", "rail": "#b71c1c", "gnd": "#111111", "nc": "#9e9e9e", "note": "#37474f",
    "rec": "#d84315", "zone": "#90a4ae",
}

# Rails: nominal, min, max (volts): the band each rail is designed to stay in.
RAILS = OrderedDict([
    ("+12V", (12.8, 10.0, 14.6)), ("+12V_FU", (12.8, 10.0, 14.6)), ("+12V_SW", (12.8, 10.0, 14.6)),
    ("+12V_F", (12.4, 9.6, 14.2)), ("+12V_P", (12.4, 9.6, 14.2)),
    ("+5V", (5.10, 4.95, 5.25)), ("+5V_ESP", (4.75, 4.55, 4.95)), ("+5V_HMI", (4.75, 4.55, 4.95)),
    ("+3V3", (3.30, 3.20, 3.40)), ("+3V3_P", (3.30, 3.20, 3.40)),
])
GND = "GND"
NC = "NC"


def esc(s):
    return str(s).replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def f(v):
    return ("%.2f" % v).rstrip("0").rstrip(".")


def tw(s, size):
    """Approximate text width in mm (Arial)."""
    return len(str(s)) * size * 0.56


def read_pins(node):
    path = os.path.join(ROOT, "AgroSmart_Node%s" % node, "pins.h")
    pins = OrderedDict()
    with open(path, encoding="utf-8") as fh:
        for line in fh:
            m = re.match(r"\s*#define\s+(\w+_PIN|PIN_\w+)\s+(\d+)\b", line)
            if m:
                pins[m.group(1)] = int(m.group(2))
    return pins


# ───────────────────────────────────────── design model ─────────────────────────────────────────
class Design:
    def __init__(self, key, title, pins_h=None):
        self.key, self.title, self.pins_h = key, title, pins_h
        self.parts = OrderedDict()      # ref -> dict
        self.nets = OrderedDict()       # net -> ["REF.pin", ...]
        self.pinnet = {}                # "REF.pin" -> net
        self.errors = []
        self.used_macros = set()

    def part(self, ref, name, value, pins, group, rec=False):
        if ref in self.parts:
            self.errors.append("%s: designator used twice" % ref)
        self.parts[ref] = dict(name=name, value=value, pins=OrderedDict(pins), group=group, rec=rec)

    def conn(self, net, ref, pin):
        key = "%s.%s" % (ref, pin)
        if ref not in self.parts or pin not in self.parts[ref]["pins"]:
            self.errors.append("%s: no such pin" % key)
            return
        if key in self.pinnet:
            if self.pinnet[key] != net:
                self.errors.append("%s is on two nets: %s and %s" % (key, self.pinnet[key], net))
            return
        self.pinnet[key] = net
        if net != NC:
            self.nets.setdefault(net, []).append(key)

    def kind(self, key):
        ref, pin = key.split(".", 1)
        return self.parts[ref]["pins"][pin][1]

    def plabel(self, key):
        ref, pin = key.split(".", 1)
        return "%s.%s" % (ref, self.parts[ref]["pins"][pin][0])

    def check(self):
        errs = list(self.errors)
        for ref, p in self.parts.items():
            for pin, (label, kind) in p["pins"].items():
                key = "%s.%s" % (ref, pin)
                if key not in self.pinnet:
                    errs.append("%s (%s) is not connected" % (key, label))
                elif self.pinnet[key] == NC and kind not in ("io33", "src", "nc"):
                    errs.append("%s (%s) is marked NC but is a %s pin" % (key, label, kind))
        for net, keys in self.nets.items():
            if len(keys) < 2:
                errs.append("net %s has only one connection (%s)" % (net, ", ".join(keys)))
            kinds = [self.kind(k) for k in keys]
            if "o5" in kinds and "io33" in kinds:
                errs.append("net %s joins a 5 V output to a 3.3 V-only pin" % net)
            for k in keys:
                kd = self.kind(k)
                if (net in RAILS or net == GND) and kd in ("io33", "o5", "o33", "in"):
                    errs.append("%s (logic pin) is tied to %s" % (k, net))
                if isinstance(kd, tuple) and kd[0] == "sup":
                    if net not in RAILS:
                        errs.append("%s is a supply pin on non-rail net %s" % (k, net))
                    else:
                        _, lo, hi = RAILS[net]
                        if lo < kd[1] - 1e-9 or hi > kd[2] + 1e-9:
                            errs.append("%s needs %.2f-%.2f V but %s spans %.2f-%.2f V" % (k, kd[1], kd[2], net, lo, hi))
                if kd == "gnd" and net != GND:
                    errs.append("%s is a ground pin on net %s" % (k, net))
                if kd == "src" and net not in RAILS and net != NC:
                    errs.append("%s is a supply output on non-rail net %s" % (k, net))
        if self.pins_h is not None:
            for macro, gpio in self.pins_h.items():
                if macro not in self.used_macros:
                    errs.append("pins.h %s (GPIO %d) is not on the sheet" % (macro, gpio))
        return errs


# ───────────────────────────────────────── drawing ─────────────────────────────────────────
class Sheet:
    def __init__(self, no, title, sheet_n, design=None):
        self.no, self.title, self.n = no, title, sheet_n
        self.D = design
        self.p = []
        self.anchors = []   # (x, y, net, kind)  kind: pin | label | stub
        self.segs = []      # (x1, y1, x2, y2, net)

    # primitives
    def add(self, s):
        self.p.append(s)

    def line(self, x1, y1, x2, y2, stroke="#000", sw=0.25, dash=None):
        d = ' stroke-dasharray="%s"' % dash if dash else ""
        self.add('<line x1="%s" y1="%s" x2="%s" y2="%s" stroke="%s" stroke-width="%s" stroke-linecap="round"%s/>'
                 % (f(x1), f(y1), f(x2), f(y2), stroke, f(sw), d))

    def rect(self, x, y, w, h, fill="none", stroke="#000", sw=0.25, dash=None, rx=0):
        d = ' stroke-dasharray="%s"' % dash if dash else ""
        self.add('<rect x="%s" y="%s" width="%s" height="%s" rx="%s" fill="%s" stroke="%s" stroke-width="%s"%s/>'
                 % (f(x), f(y), f(w), f(h), f(rx), fill, stroke, f(sw), d))

    def circle(self, x, y, r, fill="none", stroke="#000", sw=0.25):
        self.add('<circle cx="%s" cy="%s" r="%s" fill="%s" stroke="%s" stroke-width="%s"/>'
                 % (f(x), f(y), f(r), fill, stroke, f(sw)))

    def poly(self, pts, fill="none", stroke="#000", sw=0.25):
        self.add('<polygon points="%s" fill="%s" stroke="%s" stroke-width="%s" stroke-linejoin="round"/>'
                 % (" ".join("%s,%s" % (f(a), f(b)) for a, b in pts), fill, stroke, f(sw)))

    def arrow(self, x1, y1, x2, y2, stroke="#37474f", sw=0.5, both=False):
        self.line(x1, y1, x2, y2, stroke=stroke, sw=sw)
        for (ax, ay, bx, by) in ([(x1, y1, x2, y2)] + ([(x2, y2, x1, y1)] if both else [])):
            dx, dy = bx - ax, by - ay
            L = (dx * dx + dy * dy) ** 0.5
            ux, uy = dx / L, dy / L
            px, py = -uy, ux
            self.poly([(bx, by), (bx - ux * 3 + px * 1.3, by - uy * 3 + py * 1.3),
                       (bx - ux * 3 - px * 1.3, by - uy * 3 - py * 1.3)], fill=stroke, stroke=stroke, sw=0.1)

    def text(self, x, y, s, size=2.2, anchor="start", fill=None, weight="normal", italic=False):
        it = ' font-style="italic"' if italic else ""
        self.add('<text x="%s" y="%s" font-size="%s" text-anchor="%s" fill="%s" font-weight="%s"%s>%s</text>'
                 % (f(x), f(y), f(size), anchor, fill or COL["text"], weight, it, esc(s)))

    # connectivity-aware drawing
    def wire(self, net, *pts):
        for (x1, y1), (x2, y2) in zip(pts, pts[1:]):
            if abs(x1 - x2) > 1e-6 and abs(y1 - y2) > 1e-6:
                raise ValueError("wire %s not orthogonal: %s -> %s" % (net, (x1, y1), (x2, y2)))
            if abs(x1 - x2) < 1e-6 and abs(y1 - y2) < 1e-6:
                continue
            self.segs.append((x1, y1, x2, y2, net))
            self.line(x1, y1, x2, y2, stroke=COL["wire"], sw=0.3)

    def anchor(self, x, y, net, kind="pin"):
        self.anchors.append((round(x, 3), round(y, 3), net, kind))

    def label(self, x, y, net, d="R", size=2.15, stub=False):
        """Net label at (x, y) extending in direction d (R, L, U, D)."""
        self.anchor(x, y, net, "stub" if stub else "label")
        if net == GND:
            return self.ground(x, y, d)
        if net == NC:
            self.line(x - 1, y - 1, x + 1, y + 1, stroke=COL["nc"], sw=0.3)
            self.line(x - 1, y + 1, x + 1, y - 1, stroke=COL["nc"], sw=0.3)
            if d in ("R", "L"):
                self.text(x + (1.8 if d == "R" else -1.8), y + 0.8, "NC", size=1.9,
                          anchor="start" if d == "R" else "end", fill=COL["nc"])
            return
        rail = net in RAILS
        col = COL["rail"] if rail else COL["sig"]
        w = tw(net, size) + 3.4
        hh = 1.85
        wt = "bold" if rail else "normal"
        if d in ("R", "L"):
            s = 1 if d == "R" else -1
            pts = [(x, y), (x + s * 1.6, y - hh), (x + s * w, y - hh), (x + s * w, y + hh), (x + s * 1.6, y + hh)]
            self.poly(pts, fill="#ffffff", stroke=col, sw=0.28)
            self.text(x + s * (1.6 + (w - 1.6) / 2), y + size * 0.36, net, size=size, anchor="middle", fill=col, weight=wt)
        else:
            s = 1 if d == "D" else -1
            self.line(x, y, x, y + s * 1.4, stroke=col, sw=0.3)
            yy = y + s * 1.4
            y_top = min(yy, yy + s * 3.7)
            self.rect(x - w / 2, y_top, w, 3.7, fill="#ffffff", stroke=col, sw=0.28)
            self.text(x, y_top + 1.85 + size * 0.36, net, size=size, anchor="middle", fill=col, weight=wt)

    def ground(self, x, y, d="D"):
        c = COL["gnd"]
        if d in ("D", "U"):
            s = 1 if d == "D" else -1
            self.line(x, y, x, y + s * 1.6, stroke=c, sw=0.3)
            for i, hw in enumerate((2.1, 1.35, 0.6)):
                yy = y + s * (1.6 + i * 0.75)
                self.line(x - hw, yy, x + hw, yy, stroke=c, sw=0.35)
        else:
            s = 1 if d == "R" else -1
            self.line(x, y, x + s * 1.6, y, stroke=c, sw=0.3)
            for i, hw in enumerate((2.1, 1.35, 0.6)):
                xx = x + s * (1.6 + i * 0.75)
                self.line(xx, y - hw, xx, y + hw, stroke=c, sw=0.35)

    def module(self, ref, name, x, y, w, left=(), right=(), spec="", value="", group="Modules", rec=False,
               under=None, fill=None):
        """left / right: rows of (pin_id, label, net, kind, mode) or None for an empty row.
        mode 'label' puts a net label at the stub end, 'wire' leaves the end for a wire.
        Returns ({pin_id: (x_end, y)}, height)."""
        n = max(len(left), len(right), 1)
        h = HEAD + (n - 1) * PITCH + 4.5
        pins = [(row[0], (row[1], row[3])) for row in list(left) + list(right) if row]
        self.D.part(ref, name, value or spec, pins, group, rec)
        self.rect(x, y, w, h, fill=fill or COL["fill"], stroke=COL["body"], sw=0.4)
        self.line(x, y + 9.6, x + w, y + 9.6, stroke=COL["body"], sw=0.2)
        self.text(x + 1.6, y + 4.3, ref, size=2.6, weight="bold", fill=COL["body"])
        self.text(x + 2.8 + tw(ref, 2.6), y + 4.3, name, size=2.25, weight="bold")
        self.text(x + 1.6, y + 8.2, spec, size=1.8, fill=COL["rec"] if rec else COL["dim"])
        ends = {}
        for side, rows in (("L", left), ("R", right)):
            for i, row in enumerate(rows):
                if not row:
                    continue
                pid, label, net, kind, mode = row
                yy = y + HEAD + i * PITCH
                if side == "L":
                    x0, x1 = x, x - STUB
                    self.text(x + 1.5, yy + 0.75, label, size=2.0)
                else:
                    x0, x1 = x + w, x + w + STUB
                    self.text(x + w - 1.5, yy + 0.75, label, size=2.0, anchor="end")
                self.line(x0, yy, x1, yy, stroke=COL["nc"] if net == NC else COL["body"], sw=0.3)
                self.D.conn(net, ref, pid)
                ends[pid] = (x1, yy)
                if mode == "label":
                    self.label(x1, yy, net, side, stub=True)
                else:
                    self.anchor(x1, yy, net, "pin")
        for i, t in enumerate(under or []):
            self.text(x + 1, y + h + 3.0 + i * 2.6, t, size=1.8, fill=COL["dim"], italic=True)
        return ends, h

    def two(self, kind, ref, value, x, y, orient, net1, net2, name, group="Passives", L=10.0, side=None,
            rec=False, pins=("1", "2")):
        """Two-terminal symbol from (x, y) along orient (R, L, D, U); terminal 1 at (x, y).
        For diodes terminal 1 is the anode. Returns the far terminal."""
        dx, dy = {"R": (1, 0), "L": (-1, 0), "D": (0, 1), "U": (0, -1)}[orient]
        x2, y2 = x + dx * L, y + dy * L
        ang = {"R": 0, "D": 90, "L": 180, "U": 270}[orient]
        self.D.part(ref, name, value, [(pins[0], (pins[0], "pas")), (pins[1], (pins[1], "pas"))], group, rec)
        self.D.conn(net1, ref, pins[0])
        self.D.conn(net2, ref, pins[1])
        self.anchor(x, y, net1, "pin")
        self.anchor(x2, y2, net2, "pin")
        self.add('<g transform="translate(%s %s) rotate(%s)">%s</g>' % (f(x), f(y), ang, symbol(kind, L)))
        col = COL["rec"] if rec else COL["text"]
        mx, my = (x + x2) / 2, (y + y2) / 2
        side = side or ("U" if orient in ("R", "L") else "R")
        if side == "none":
            pass
        elif side == "U":
            self.text(mx, my - 2.9, "%s  %s" % (ref, value), size=1.9, anchor="middle", fill=col)
        elif side == "B":
            self.text(mx, my + 4.7, "%s  %s" % (ref, value), size=1.9, anchor="middle", fill=col)
        elif side == "R":
            self.text(mx + 3.0, my - 0.4, ref, size=1.95, fill=col, weight="bold")
            self.text(mx + 3.0, my + 2.2, value, size=1.8, fill=col)
        else:
            self.text(mx - 3.0, my - 0.4, ref, size=1.95, anchor="end", fill=col, weight="bold")
            self.text(mx - 3.0, my + 2.2, value, size=1.8, anchor="end", fill=col)
        return (x2, y2)

    def testpoint(self, ref, x, y, net, d="U"):
        """Test point pad with a short lead starting at (x, y), which must sit on a wire or label of `net`."""
        self.D.part(ref, "Test point", "loop / pad", [("1", ("1", "pas"))], "Test points")
        self.D.conn(net, ref, "1")
        self.anchor(x, y, net, "pin")
        dx, dy = {"R": (1, 0), "L": (-1, 0), "D": (0, 1), "U": (0, -1)}[d]
        self.line(x, y, x + dx * 2.4, y + dy * 2.4, stroke=COL["body"], sw=0.3)
        cx, cy = x + dx * 3.4, y + dy * 3.4
        self.circle(cx, cy, 1.0, fill="#ffffff", stroke=COL["body"], sw=0.3)
        if d == "U":
            self.text(cx, cy - 1.8, ref, size=1.85, anchor="middle", weight="bold")
        elif d == "D":
            self.text(cx, cy + 3.4, ref, size=1.85, anchor="middle", weight="bold")
        else:
            self.text(cx + dx * 1.8, cy + 0.7, ref, size=1.85, anchor="start" if dx > 0 else "end", weight="bold")

    def zone(self, x, y, w, h, title):
        self.rect(x, y, w, h, stroke=COL["zone"], sw=0.3, dash="2.5 1.5", rx=1.5)
        self.text(x + 2, y + 3.8, title, size=2.3, weight="bold", fill="#546e7a")

    def notes(self, x, y, w, items, title="NOTES", size=1.95, lh=2.75):
        lines = []
        maxc = int((w - 9) / (size * 0.5))
        for i, t in enumerate(items, 1):
            cur, first = "", True
            for wd in t.split():
                if cur and len(cur) + len(wd) + 1 > maxc:
                    lines.append(("%d." % i if first else "", cur))
                    cur, first = wd, False
                else:
                    cur = (cur + " " + wd).strip()
            lines.append(("%d." % i if first else "", cur))
        h = 7.2 + len(lines) * lh + 1.5
        self.rect(x, y, w, h, fill="#fafafa", stroke="#9e9e9e", sw=0.3)
        self.text(x + 2, y + 4.6, title, size=2.4, weight="bold")
        for j, (num, s) in enumerate(lines):
            yy = y + 8.6 + j * lh
            self.text(x + 2.2, yy, num, size=size, weight="bold", fill=COL["note"])
            self.text(x + 7.0, yy, s, size=size, fill=COL["note"])
        return h

    # geometry check + junction dots
    def geo_check(self):
        errs = []
        segs = self.segs

        def on(px, py, s, interior=False):
            x1, y1, x2, y2, _ = s
            e = 1e-3
            if abs(x1 - x2) < e:
                if abs(px - x1) > e:
                    return False
                lo, hi = sorted((y1, y2))
                return lo + e < py < hi - e if interior else lo - e <= py <= hi + e
            if abs(py - y1) > e:
                return False
            lo, hi = sorted((x1, x2))
            return lo + e < px < hi - e if interior else lo - e <= px <= hi + e

        def same(a, b):
            return abs(a[0] - b[0]) < 1e-3 and abs(a[1] - b[1]) < 1e-3

        ends = []   # (point, net, seg index)
        for i, s in enumerate(segs):
            ends.append(((s[0], s[1]), s[4], i))
            ends.append(((s[2], s[3]), s[4], i))
        for p, net, i in ends:
            ok = any(same(p, (a[0], a[1])) and a[2] == net for a in self.anchors)
            ok = ok or any(j != i and s[4] == net and on(p[0], p[1], s) for j, s in enumerate(segs))
            if not ok:
                errs.append("wire end of %s at (%.1f, %.1f) is not connected" % (net, p[0], p[1]))
        pts = [(p, net) for p, net, _ in ends] + [((a[0], a[1]), a[2]) for a in self.anchors]
        for p, net in pts:
            for s in segs:
                if s[4] != net and on(p[0], p[1], s):
                    errs.append("%s at (%.1f, %.1f) touches a wire of %s" % (net, p[0], p[1], s[4]))
            for a in self.anchors:
                if a[2] != net and same(p, (a[0], a[1])):
                    errs.append("%s and %s meet at (%.1f, %.1f)" % (net, a[2], p[0], p[1]))
        for i, s1 in enumerate(segs):
            for s2 in segs[i + 1:]:
                if s1[4] == s2[4]:
                    continue
                v, hz = (s1, s2) if abs(s1[0] - s1[2]) < 1e-6 else (s2, s1)
                if abs(v[0] - v[2]) > 1e-6 or abs(hz[1] - hz[3]) > 1e-6:
                    continue
                if on(v[0], hz[1], hz, interior=True) and on(v[0], hz[1], v, interior=True):
                    errs.append("wires of %s and %s cross at (%.1f, %.1f)" % (v[4], hz[4], v[0], hz[1]))
        for a in self.anchors:
            if a[3] in ("stub",):
                continue
            p = (a[0], a[1])
            ok = any(s[4] == a[2] and on(p[0], p[1], s) for s in segs)
            ok = ok or any(b is not a and same(p, (b[0], b[1])) and b[2] == a[2] for b in self.anchors)
            if not ok:
                errs.append("%s %s at (%.1f, %.1f) has no wire" % (a[3], a[2], p[0], p[1]))
        # junction dots: three or more connections at one point, or a T onto a wire's interior
        count = defaultdict(int)
        for p, net, _ in ends:
            count[(round(p[0], 2), round(p[1], 2), net)] += 1
        for a in self.anchors:
            if a[3] == "pin":
                count[(round(a[0], 2), round(a[1], 2), a[2])] += 1
        dots = set((x, y) for (x, y, net), c in count.items() if c >= 3)
        for p, net in [(p, n) for p, n, _ in ends] + [((a[0], a[1]), a[2]) for a in self.anchors if a[3] == "pin"]:
            if any(s[4] == net and on(p[0], p[1], s, interior=True) for s in segs):
                dots.add((round(p[0], 2), round(p[1], 2)))
        for x, y in sorted(dots):
            self.circle(x, y, 0.6, fill=COL["wire"], stroke=COL["wire"], sw=0.1)
        return sorted(set(errs))

    def svg(self):
        tb = ['<rect x="6" y="6" width="%s" height="%s" fill="none" stroke="#000" stroke-width="0.6"/>'
              % (f(W - 12), f(H - 12))]
        for i in range(8):
            x = 6 + (W - 12) * (i + 0.5) / 8
            tb.append('<text x="%s" y="9.6" font-size="2.3" text-anchor="middle" fill="#888">%d</text>' % (f(x), i + 1))
            if i:
                xx = 6 + (W - 12) * i / 8
                tb.append('<line x1="%s" y1="6" x2="%s" y2="10.5" stroke="#888" stroke-width="0.2"/>' % (f(xx), f(xx)))
        for i in range(6):
            y = 6 + (H - 12) * (i + 0.5) / 6
            tb.append('<text x="8.5" y="%s" font-size="2.3" text-anchor="middle" fill="#888">%s</text>'
                      % (f(y + 0.8), "ABCDEF"[i]))
            if i:
                yy = 6 + (H - 12) * i / 6
                tb.append('<line x1="6" y1="%s" x2="10.5" y2="%s" stroke="#888" stroke-width="0.2"/>' % (f(yy), f(yy)))
        x0, y0, bw, bh = W - 156, H - 40, 150, 34
        tb.append('<rect x="%s" y="%s" width="%s" height="%s" fill="#fff" stroke="#000" stroke-width="0.45"/>'
                  % (f(x0), f(y0), f(bw), f(bh)))
        for yy in (y0 + 10, y0 + 22):
            tb.append('<line x1="%s" y1="%s" x2="%s" y2="%s" stroke="#000" stroke-width="0.25"/>'
                      % (f(x0), f(yy), f(x0 + bw), f(yy)))
        for xx in (x0 + 56, x0 + 104):
            tb.append('<line x1="%s" y1="%s" x2="%s" y2="%s" stroke="#000" stroke-width="0.25"/>'
                      % (f(xx), f(y0 + 22), f(xx), f(y0 + bh)))

        def t(x, y, s, size, weight="normal", fill="#000"):
            tb.append('<text x="%s" y="%s" font-size="%s" font-weight="%s" fill="%s">%s</text>'
                      % (f(x), f(y), f(size), weight, fill, esc(s)))
        t(x0 + 3, y0 + 4.5, "SRIJAN · AgroSmart precision irrigation", 2.5, "bold")
        t(x0 + 3, y0 + 8.3, "Reference circuit, module level: basis for the PCB layout", 1.95, fill="#444")
        t(x0 + 3, y0 + 18.0, "%s   %s" % (self.no, self.title), 4.0, "bold")
        t(x0 + 3, y0 + 26.0, "Drawn by", 1.8, fill="#666")
        t(x0 + 3, y0 + 30.8, AUTHOR, 2.2)
        t(x0 + 59, y0 + 26.0, "Date", 1.8, fill="#666")
        t(x0 + 85, y0 + 26.0, "Rev", 1.8, fill="#666")
        t(x0 + 59, y0 + 30.8, DATE, 2.2)
        t(x0 + 85, y0 + 30.8, REV, 2.2, "bold")
        t(x0 + 107, y0 + 26.0, "Sheet / size", 1.8, fill="#666")
        t(x0 + 107, y0 + 30.8, "%d of %d   A3" % (self.n, TOTAL), 2.2)
        head = ('<svg xmlns="http://www.w3.org/2000/svg" width="%smm" height="%smm" viewBox="0 0 %s %s" '
                'font-family="Arial, Helvetica, sans-serif">' % (f(W), f(H), f(W), f(H)))
        return head + '<rect x="0" y="0" width="%s" height="%s" fill="#ffffff"/>' % (f(W), f(H)) + \
            "".join(self.p + tb) + "</svg>\n"


def symbol(kind, L):
    """SVG of a two-terminal symbol from (0,0) to (L,0) in local coordinates."""
    st = 'stroke="%s" stroke-width="0.3" fill="none" stroke-linecap="round" stroke-linejoin="round"' % COL["body"]
    m = L / 2.0
    out = []

    def ln(x1, y1, x2, y2):
        out.append('<line x1="%s" y1="%s" x2="%s" y2="%s" %s/>' % (f(x1), f(y1), f(x2), f(y2), st))

    def pg(pts, fill="none"):
        out.append('<polygon points="%s" %s/>' % (" ".join("%s,%s" % (f(a), f(b)) for a, b in pts),
                                                  st.replace('fill="none"', 'fill="%s"' % fill)))
    if kind == "R":
        ln(0, 0, m - 2.6, 0)
        ln(m + 2.6, 0, L, 0)
        out.append('<rect x="%s" y="-1.1" width="5.2" height="2.2" %s/>' % (f(m - 2.6), st))
    elif kind in ("C", "CP"):
        ln(0, 0, m - 0.6, 0)
        ln(m + 0.6, 0, L, 0)
        ln(m - 0.6, -2.0, m - 0.6, 2.0)
        if kind == "CP":
            out.append('<path d="M %s -2.0 Q %s 0 %s 2.0" %s/>' % (f(m + 1.2), f(m + 0.4), f(m + 1.2), st))
            out.append('<text x="%s" y="-2.2" font-size="1.9" fill="%s" stroke="none">+</text>' % (f(m - 2.6), COL["body"]))
        else:
            ln(m + 0.6, -2.0, m + 0.6, 2.0)
    elif kind in ("D", "DS", "TVS", "LED"):
        ln(0, 0, m - 1.6, 0)
        ln(m + 1.6, 0, L, 0)
        pg([(m - 1.6, -1.6), (m - 1.6, 1.6), (m + 1.6, 0)], fill="#ffffff")
        ln(m + 1.6, -1.6, m + 1.6, 1.6)
        if kind == "DS":
            ln(m + 1.6, -1.6, m + 2.2, -1.6)
            ln(m + 2.2, -1.6, m + 2.2, -1.0)
            ln(m + 1.6, 1.6, m + 1.0, 1.6)
            ln(m + 1.0, 1.6, m + 1.0, 1.0)
        if kind == "TVS":
            ln(m + 1.6, -1.6, m + 2.3, -2.2)
            ln(m + 1.6, 1.6, m + 0.9, 2.2)
        if kind == "LED":
            for ox in (-0.6, 0.9):
                ln(m + ox, -2.0, m + ox + 1.3, -3.3)
                pg([(m + ox + 1.3, -3.3), (m + ox + 0.5, -3.1), (m + ox + 1.1, -2.5)], fill=COL["body"])
    elif kind == "F":
        ln(0, 0, m - 2.8, 0)
        ln(m + 2.8, 0, L, 0)
        out.append('<rect x="%s" y="-1.0" width="5.6" height="2.0" %s/>' % (f(m - 2.8), st))
        ln(m - 2.8, 0, m + 2.8, 0)
    elif kind == "SW":
        ln(0, 0, m - 2.2, 0)
        ln(m + 2.2, 0, L, 0)
        out.append('<circle cx="%s" cy="0" r="0.45" %s/>' % (f(m - 2.2), st))
        out.append('<circle cx="%s" cy="0" r="0.45" %s/>' % (f(m + 2.2), st))
        ln(m - 1.8, -0.2, m + 2.4, -2.2)
    elif kind == "ESTOP":
        ln(0, 0, m - 2.4, 0)
        ln(m + 2.4, 0, L, 0)
        ln(m - 2.4, 0, m - 2.4, 0.9)
        ln(m + 2.4, 0, m + 2.4, 0.9)
        ln(m - 2.9, 0.9, m + 2.9, 0.9)
        ln(m, 0.9, m, -2.2)
        out.append('<path d="M %s -2.2 A 2.2 1.3 0 0 1 %s -2.2 Z" %s/>' % (f(m - 2.2), f(m + 2.2), st))
    elif kind == "M":
        ln(0, 0, m - 2.8, 0)
        ln(m + 2.8, 0, L, 0)
        out.append('<circle cx="%s" cy="0" r="2.8" %s/>' % (f(m), st))
    elif kind == "SOL":
        ln(0, 0, m - 2.6, 0)
        ln(m + 2.6, 0, L, 0)
        out.append('<rect x="%s" y="-1.8" width="5.2" height="3.6" %s/>' % (f(m - 2.6), st))
        ln(m - 2.6, 1.8, m + 2.6, -1.8)
    else:
        raise ValueError(kind)
    return "".join(out)


def motor_letter(sh, x, y):
    sh.text(x, y + 1.0, "M", size=2.8, anchor="middle", fill=COL["body"], weight="bold")


# ───────────────────────────────────────── shared blocks ─────────────────────────────────────────
def esp32(sh, x, y, left, right):
    """ESP32 DevKit V1. Rows: (macro | 'GPIOn' | 'VIN' | '3V3' | 'GND', net, mode) or None.
    GPIO numbers come from pins.h through the macro names."""
    D = sh.D

    def rows(spec):
        out = []
        for item in spec:
            if item is None:
                out.append(None)
                continue
            what, net, mode = item
            if what in ("VIN", "3V3", "GND"):
                kind = {"VIN": ("sup", 4.5, 12.0), "3V3": "src", "GND": "gnd"}[what]
                out.append((what, what, net, kind, mode))
                continue
            gpio = D.pins_h[what]
            D.used_macros.add(what)
            out.append(("GPIO%d" % gpio, "IO%d" % gpio, net, "io33", mode))
        return out
    ends, h = sh.module("A1", "ESP32 DevKit V1", x, y, 44, left=rows(left), right=rows(right),
                        spec="ESP32-WROOM-32, 30-pin, 2 x 15 headers")
    return ends, h


def gpio(sh, ends, macro):
    return ends["GPIO%d" % sh.D.pins_h[macro]]


def lora(sh, x, y, nets, vcc):
    order = ["SCK", "MISO", "MOSI", "NSS", "RST", "DIO0"]
    kinds = {"SCK": "in", "MISO": "o33", "MOSI": "in", "NSS": "in", "RST": "in", "DIO0": "o33"}
    right = [(p, p, nets[p], kinds[p], "wire") for p in order]
    left = [("VCC", "3.3V", vcc, ("sup", 1.8, 3.7), "label"), ("GND", "GND", GND, "gnd", "label")]
    ends, h = sh.module("A2", "LoRa SX1278 Ra-02", x, y, 38, left=left, right=right,
                        spec="Ai-Thinker Ra-02, 433 MHz, 3.3 V only")
    # antenna on the module's u.FL socket
    D = sh.D
    D.parts["A2"]["pins"]["ANT"] = ("ANT", "pas")
    D.part("ANT1", "Antenna 433 MHz", "quarter-wave, SMA, with u.FL-SMA pigtail", [("1", ("1", "pas"))], "RF")
    D.conn("RF_ANT", "A2", "ANT")
    D.conn("RF_ANT", "ANT1", "1")
    ax = x + 30
    c = COL["body"]
    sh.line(ax, y, ax, y - 6, stroke=c, sw=0.3)
    sh.line(ax - 2.6, y - 10, ax, y - 6, stroke=c, sw=0.3)
    sh.line(ax + 2.6, y - 10, ax, y - 6, stroke=c, sw=0.3)
    sh.line(ax, y - 10.5, ax, y - 6, stroke=c, sw=0.3)
    sh.text(ax + 3.6, y - 7.4, "ANT1  433 MHz antenna", size=1.9, weight="bold")
    sh.text(ax + 3.6, y - 4.8, "u.FL -> SMA pigtail; fit before power-on", size=1.75, fill=COL["dim"])
    return ends, h


def decaps(sh, x, y, net, caps, gap=14.0, caption=None):
    """Rail label at (x, y) pointing left, a short bus, capacitors hanging to ground."""
    xe = x + 6 + (len(caps) - 1) * gap
    sh.label(x, y, net, "L")
    sh.wire(net, (x, y), (xe, y))
    for i, (ref, val, kind, name, rec) in enumerate(caps):
        cx = x + 6 + i * gap
        sh.two(kind, ref, val, cx, y, "D", net, GND, name, L=8.0, side="R", rec=rec,
               pins=("+", "-") if kind == "CP" else ("1", "2"))
        sh.label(cx, y + 8.0, GND, "D")
    if caption:
        sh.text(x - 10, y - 4.2, caption, size=1.8, fill=COL["dim"], italic=True)


def shunt(sh, kind, ref, val, x, y, net, name, rec=False, L=9.0, diode=False, side="R"):
    """Part from rail point (x, y) down to ground. Diodes are drawn cathode up (reverse biased)."""
    if diode:
        sh.two(kind, ref, val, x, y + L, "U", GND, net, name, group="Power", L=L, side=side, rec=rec, pins=("A", "K"))
    else:
        sh.two(kind, ref, val, x, y, "D", net, GND, name, L=L, side=side, rec=rec,
               pins=("+", "-") if kind == "CP" else ("1", "2"))
    sh.label(x, y + L, GND, "D")


def buck(sh, ref, name, spec, x, y, in_net, out_net, vin=(4.5, 40.0), rec=False):
    left = [("IN+", "IN+", in_net, ("sup",) + vin, "wire"), ("IN-", "IN-", GND, "gnd", "label")]
    right = [("OUT+", "OUT+", out_net, "src", "wire"), ("OUT-", "OUT-", GND, "gnd", "label")]
    return sh.module(ref, name, x, y, 32, left=left, right=right, spec=spec, group="Power", rec=rec)


def led_chain(sh, start, net, rref, rval, dref, colour, direction="R", rec=False):
    """GPIO end -> R -> LED -> ground, drawn horizontally."""
    s = 1 if direction == "R" else -1
    x, y = start
    x0 = x + s * 7
    sh.wire(net, (x, y), (x0, y))
    k = sh.two("R", rref, rval, x0, y, direction, net, net + "_A", "Resistor", rec=rec, side="none")
    sh.wire(net + "_A", k, (k[0] + s * 2, y))
    e = sh.two("LED", dref, colour, k[0] + s * 2, y, direction, net + "_A", GND, "LED 5 mm", group="Indicators",
               pins=("A", "K"), side="none")
    sh.label(e[0], y, GND, direction)
    cap = "%s %s  ·  %s %s" % (rref, rval, dref, colour)
    sh.text(e[0] + s * 6.5, y + 0.7, cap, size=1.85, anchor="start" if s > 0 else "end",
            fill=COL["rec"] if rec else COL["text"])


# ───────────────────────────────────────── RC-01 Node A ─────────────────────────────────────────
def sheet_node_a():
    D = Design("A", "Node A field sensor", read_pins("A"))
    sh = Sheet("RC-01", "Node A - field sensor", 2, D)
    sh.text(14, 19, "NODE A  ·  FIELD SENSOR", size=5.0, weight="bold")
    sh.text(14, 24.5, "Soil probe on RS-485 (Modbus RTU), GPS position and time, LoRa uplink to Node B, four status LEDs; "
                      "12 V battery. GPIO numbers are read from AgroSmart_NodeA/pins.h.", size=2.25, fill=COL["dim"])
    ey = 46
    lnet = {"SCK": "LORA_SCK", "MISO": "LORA_MISO", "MOSI": "LORA_MOSI", "NSS": "LORA_NSS", "RST": "LORA_RST",
            "DIO0": "LORA_DIO0"}
    lmac = {"SCK": "LORA_SCK_PIN", "MISO": "LORA_MISO_PIN", "MOSI": "LORA_MOSI_PIN", "NSS": "LORA_SS_PIN",
            "RST": "LORA_RST_PIN", "DIO0": "LORA_DIO0_PIN"}
    order = ["SCK", "MISO", "MOSI", "NSS", "RST", "DIO0"]
    left = [(lmac[p], lnet[p], "wire") for p in order] + [None] * 4 + \
        [("GPS_RX_PIN", "GPS_TXD", "wire"), ("GPS_TX_PIN", "GPS_RXD", "wire"), None, None, None]
    right = [("TX2_PIN", "RS485_DI", "wire"), ("RE_DE_PIN", "RS485_DIR", "wire"), None,
             ("RX2_PIN", "RS485_RX", "wire"), None, None, None,
             ("PIN_LED_WHITE", "LED_W", "wire"), ("PIN_LED_GREEN", "LED_G", "wire"),
             ("PIN_LED_YELLOW", "LED_Y", "wire"), ("PIN_LED_RED", "LED_R", "wire"), None,
             ("VIN", "+5V_ESP", "label"), ("3V3", "+3V3", "label"), ("GND", GND, "label")]
    e, eh = esp32(sh, 168, ey, left, right)

    l, lh = lora(sh, 62, ey, lnet, "+3V3")
    for p in order:
        sh.wire(lnet[p], l[p], gpio(sh, e, lmac[p]))
    decaps(sh, 26, ey + 30, "+3V3", [("C5", "100 uF 10 V", "CP", "Capacitor, electrolytic", False),
                                      ("C6", "100 nF", "C", "Capacitor, ceramic X7R", True)],
           caption="at the A2 VCC pin")

    gy = gpio(sh, e, "GPS_RX_PIN")[1] - HEAD
    g, gh = sh.module("A4", "GPS NEO-6M / M8N", 62, gy, 38,
                      left=[("VCC", "VCC", "+3V3", ("sup", 3.0, 5.0), "label"), ("GND", "GND", GND, "gnd", "label")],
                      right=[("TX", "TX", "GPS_TXD", "o33", "wire"), ("RX", "RX", "GPS_RXD", "in", "wire")],
                      spec="patch antenna, UART 9600 baud",
                      under=["PPS not used; patch antenna faces the sky"])
    sh.wire("GPS_TXD", g["TX"], gpio(sh, e, "GPS_RX_PIN"))
    sh.wire("GPS_RXD", g["RX"], gpio(sh, e, "GPS_TX_PIN"))

    mx = 290
    m, mh = sh.module("A3", "MAX485 RS-485 module", mx, ey, 36,
                      left=[("DI", "DI", "RS485_DI", "in", "wire"), ("DE", "DE", "RS485_DIR", "in", "wire"),
                            ("RE", "/RE", "RS485_DIR", "in", "wire"), ("RO", "RO", "RS485_RO5", "o5", "wire")],
                      right=[("A", "A", "RS485_A", "pas", "wire"), ("B", "B", "RS485_B", "pas", "wire"), None,
                             ("VCC", "VCC", "+5V", ("sup", 4.75, 5.25), "label"), ("GND", "GND", GND, "gnd", "label")],
                      spec="MAX485, VCC 4.75-5.25 V (5 V logic)")
    sh.wire("RS485_DI", gpio(sh, e, "TX2_PIN"), m["DI"])
    jx = m["DE"][0] - 4
    sh.wire("RS485_DIR", gpio(sh, e, "RE_DE_PIN"), m["DE"])
    sh.wire("RS485_DIR", (jx, m["DE"][1]), (jx, m["RE"][1]), m["RE"])
    ry = m["RO"][1]
    nx = 236
    sh.wire("RS485_RX", gpio(sh, e, "RX2_PIN"), (nx, ry), (nx + 6, ry))
    k = sh.two("R", "R1", "1.0 k 1%", nx + 6, ry, "R", "RS485_RX", "RS485_RO5", "Resistor", rec=True)
    sh.wire("RS485_RO5", k, m["RO"])
    sh.two("R", "R2", "2.0 k 1%", nx, ry, "D", "RS485_RX", GND, "Resistor", L=9.0, side="L", rec=True)
    sh.label(nx, ry + 9.0, GND, "D")
    sh.text(nx + 4, ry + 7.0, "R1 / R2: RO level shift 5 V -> 3.3 V", size=1.85, fill=COL["rec"], weight="bold")
    sh.text(nx + 4, ry + 9.5, "(add on the PCB; not on the bench build)", size=1.8, fill=COL["rec"])

    jx1 = 354
    j, jh = sh.module("J1", "Soil probe", jx1, ey, 28,
                      left=[("3", "A", "RS485_A", "pas", "wire"), ("4", "B", "RS485_B", "pas", "wire")],
                      right=[("1", "V+", "+12V_F", "pas", "label"), ("2", "GND", GND, "gnd", "label")],
                      spec="screw terminal, 4-pole", group="Connectors")
    sh.wire("RS485_A", m["A"], j["3"])
    sh.wire("RS485_B", m["B"], j["4"])
    zy = ey + jh + 6
    sh.zone(jx1 - 6, zy, 58, 19, "off-board")
    sh.text(jx1 - 3, zy + 8.2, "7-in-1 soil probe (ZTS-3002 class)", size=1.95)
    sh.text(jx1 - 3, zy + 11.2, "Modbus RTU, address 1, 4800 baud, 8N1", size=1.8, fill=COL["dim"])
    sh.text(jx1 - 3, zy + 14.2, "probe supply 12 V (bench build)", size=1.8, fill=COL["dim"])
    sh.text(jx1 - 3, zy + 17.0, "wire colours: see the probe's label", size=1.8, fill=COL["dim"])

    for mac, net, rref, rval, dref, colour in (
            ("PIN_LED_WHITE", "LED_W", "R3", "68 R", "D5", "white"),
            ("PIN_LED_GREEN", "LED_G", "R4", "220 R", "D6", "green"),
            ("PIN_LED_YELLOW", "LED_Y", "R5", "220 R", "D7", "yellow"),
            ("PIN_LED_RED", "LED_R", "R6", "220 R", "D8", "red")):
        led_chain(sh, gpio(sh, e, mac), net, rref, rval, dref, colour, rec=True)
    sh.text(229, gpio(sh, e, "PIN_LED_RED")[1] + 6.5, "status LEDs, about 5 mA each", size=1.8, fill=COL["dim"],
            italic=True)

    # power
    py = 194
    sh.zone(12, py - 22, 330, 40, "POWER   12 V battery -> fused, protected 12 V (probe) -> 5.10 V (ESP32 VIN, MAX485)")
    b, bh = sh.module("J2", "Battery", 18, py - HEAD, 22,
                      right=[("1", "+", "+12V", "src", "wire"), ("2", "-", GND, "gnd", "label")],
                      spec="12 V, 2-pole", group="Connectors")
    x = b["1"][0]
    sh.wire("+12V", b["1"], (x + 3, py))
    k = sh.two("F", "F1", "1 A slow", x + 3, py, "R", "+12V", "+12V_FU", "Fuse with holder", group="Power", rec=True)
    sh.wire("+12V_FU", k, (k[0] + 3, py))
    k = sh.two("SW", "S1", "SPST 2 A", k[0] + 3, py, "R", "+12V_FU", "+12V_SW", "Power switch (panel)",
               group="Power", rec=True)
    sh.wire("+12V_SW", k, (k[0] + 3, py))
    k = sh.two("DS", "D1", "SS34", k[0] + 3, py, "R", "+12V_SW", "+12V_F",
               "Schottky diode 40 V 3 A (reverse polarity)", group="Power", rec=True, pins=("A", "K"))
    n12 = k[0] + 5
    u, uh = buck(sh, "U1", "Buck 12 V -> 5 V", "LM2596 module, set 5.10 V", n12 + 52, py - HEAD, "+12V_F", "+5V",
                  rec=True)
    sh.wire("+12V_F", k, u["IN+"])
    sh.wire("+12V_F", (n12, py), (n12, py - 7))
    sh.label(n12, py - 7, "+12V_F", "U")
    shunt(sh, "TVS", "TVS1", "SMBJ15A", n12 + 8, py, "+12V_F", "TVS diode 15 V 600 W", rec=True, diode=True)
    shunt(sh, "CP", "C1", "100 uF 25 V", n12 + 22, py, "+12V_F", "Capacitor, electrolytic", rec=True)
    sh.testpoint("TP1", n12 + 32, py, "+12V_F", "U")
    n5 = u["OUT+"][0] + 8
    sh.wire("+5V", u["OUT+"], (n5 + 22, py))
    sh.wire("+5V", (n5, py), (n5, py - 7))
    sh.label(n5, py - 7, "+5V", "U")
    sh.testpoint("TP2", n5 + 6, py, "+5V", "U")
    shunt(sh, "TVS", "TVS2", "SMBJ5.0A", n5 + 12, py, "+5V", "TVS diode 5 V 600 W", rec=True, diode=True)
    k = sh.two("DS", "D2", "SS14", n5 + 22, py, "R", "+5V", "+5V_ESP", "Schottky diode 40 V 1 A (USB back-feed)",
               group="Power", rec=True, pins=("A", "K"))
    sh.wire("+5V_ESP", k, (k[0] + 30, py))
    shunt(sh, "CP", "C2", "100 uF 10 V", k[0] + 6, py, "+5V_ESP", "Capacitor, electrolytic", rec=True)
    shunt(sh, "C", "C3", "100 nF", k[0] + 21, py, "+5V_ESP", "Capacitor, ceramic X7R", rec=True)
    sh.label(k[0] + 30, py, "+5V_ESP", "R")
    sh.text(k[0] + 46, py + 0.7, "to A1 VIN", size=1.8, fill=COL["dim"], italic=True)
    tx = k[0] + 62
    sh.testpoint("TP3", tx, py, "+3V3", "U")
    sh.label(tx, py, "+3V3", "D")
    sh.testpoint("TP4", tx + 14, py, GND, "U")
    sh.label(tx + 14, py, GND, "D")

    sh.notes(12, 222, 246, [
        "Labels with the same name are connected. Rails: +12V_F fused and reverse-protected battery (probe supply); "
        "+5V buck output 5.10 V; +5V_ESP after D2 (ESP32 VIN); +3V3 from the DevKit's own regulator (3V3 pin).",
        "MAX485 runs on 5 V (datasheet 4.75-5.25 V), so RO swings to 5 V: R1/R2 bring it to 3.3 V for GPIO 16. DI, DE "
        "and /RE accept the ESP32's 3.3 V. DE and /RE are joined (GPIO 4 high = transmit).",
        "RS-485: A to A, B to B. 120 R termination only at the far end of a long cable (most MAX485 modules carry one).",
        "LoRa DIO0 is on GPIO 2, a boot-strapping pin (the firmware's documented exception). Move it to GPIO 35 only "
        "together with pins.h.",
        "LED current about 5 mA: R = (3.3 V - Vf) / I. A white LED (Vf about 3 V) needs a low value: check with the "
        "LEDs in hand.",
        "One star ground at the buck output negative; the probe and battery returns run there on their own wires.",
        "Orange: added or changed for the PCB; not in the current wiring documents (power protection, decoupling, "
        "RO level shift, LED resistor values). Everything else follows docs/hardware/node-a-wiring.md.",
        "PCB: keep copper and ground pour away from under the ESP32 module antenna; LoRa antenna outside any metal box.",
    ])
    return sh, D


# ───────────────────────────────────────── RC-02 Node B ─────────────────────────────────────────
def sheet_node_b():
    D = Design("B", "Node B gateway", read_pins("B"))
    sh = Sheet("RC-02", "Node B - gateway and decision engine", 3, D)
    sh.text(14, 19, "NODE B  ·  GATEWAY", size=5.0, weight="bold")
    sh.text(14, 24.5, "LoRa to Nodes A and C, SD log, weather (BMP280, rain gauge), RTC, five status LEDs (PCA9685), "
                      "HMI link; 12.8 V LiFePO4. GPIO numbers are read from AgroSmart_NodeB/pins.h.",
            size=2.25, fill=COL["dim"])
    ey = 46
    lnet = {"SCK": "LORA_SCK", "MISO": "LORA_MISO", "MOSI": "LORA_MOSI", "NSS": "LORA_NSS", "RST": "LORA_RST",
            "DIO0": "LORA_DIO0"}
    lmac = {"SCK": "LORA_SCK_PIN", "MISO": "LORA_MISO_PIN", "MOSI": "LORA_MOSI_PIN", "NSS": "LORA_CS_PIN",
            "RST": "LORA_RST_PIN", "DIO0": "LORA_IRQ_PIN"}
    order = ["SCK", "MISO", "MOSI", "NSS", "RST", "DIO0"]
    sdo = [("SCK", "SD_SCK_PIN", "SD_SCK"), ("MOSI", "SD_MOSI_PIN", "SD_MOSI"), ("MISO", "SD_MISO_PIN", "SD_MISO"),
           ("CS", "SD_CS_PIN", "SD_CS")]
    left = [(lmac[p], lnet[p], "wire") for p in order] + [None] * 4 + [(mac, net, "wire") for _, mac, net in sdo]
    right = [("I2C0_SDA_PIN", "I2C0_SDA", "label"), ("I2C0_SCL_PIN", "I2C0_SCL", "label"), None,
             ("I2C1_SDA_PIN", "I2C1_SDA", "label"), ("I2C1_SCL_PIN", "I2C1_SCL", "label"), None,
             ("PILINK_TX_PIN", "PILINK_TX", "label"), ("PILINK_RX_PIN", "PILINK_RX", "label"), None,
             ("VIN", "+5V_ESP", "label"), ("3V3", NC, "label"), ("GND", GND, "label")]
    e, eh = esp32(sh, 168, ey, left, right)
    sh.text(168, ey + eh + 3.2, "3V3 pin left open: peripherals run from U2 (+3V3_P);", size=1.8, fill=COL["dim"], italic=True)
    sh.text(168, ey + eh + 5.8, "never tie two 3.3 V sources together", size=1.8, fill=COL["dim"], italic=True)

    l, lh = lora(sh, 62, ey, lnet, "+3V3_P")
    for p in order:
        sh.wire(lnet[p], l[p], gpio(sh, e, lmac[p]))
    decaps(sh, 26, ey + 30, "+3V3_P", [("C3", "10 uF", "C", "Capacitor, ceramic X5R", False),
                                        ("C9", "100 nF", "C", "Capacitor, ceramic X7R", False)],
           caption="at the A2 VCC pin")

    sy = gpio(sh, e, "SD_SCK_PIN")[1] - HEAD
    s, shh = sh.module("A3", "micro-SD module", 62, sy, 38,
                       left=[("VCC", "VCC", "+5V", ("sup", 4.5, 5.5), "label"), ("GND", "GND", GND, "gnd", "label")],
                       right=[("SCK", "SCK", "SD_SCK", "in", "wire"), ("MOSI", "MOSI", "SD_MOSI", "in", "wire"),
                              ("MISO", "MISO", "SD_MISO", "o33", "wire"), ("CS", "CS", "SD_CS", "in", "wire")],
                       spec="5 V, on-board LDO + level buffer",
                       under=["FAT32, up to 32 GB (SDHC); SPI at 4 MHz"])
    for pin, mac, net in sdo:
        sh.wire(net, s[pin], gpio(sh, e, mac))
    decaps(sh, 26, sy + 32, "+5V", [("C7", "10 uF", "C", "Capacitor, ceramic X5R", False),
                                     ("C8", "100 nF", "C", "Capacitor, ceramic X7R", False)],
           caption="at the A3 VCC pin")

    # I2C-0
    sh.module("J2", "BMP280", 262, ey, 30,
              left=[("1", "3V3", "+3V3_P", ("sup", 1.71, 3.6), "label"), ("2", "GND", GND, "gnd", "label"),
                    ("3", "SDA", "I2C0_SDA", "in", "label"), ("4", "SCL", "I2C0_SCL", "in", "label")],
              spec="4-pin header to the sensor", group="Connectors",
              under=["I2C 0x76 (SDO to GND, CSB to VCC)", "3.6 V maximum: never 5 V"])
    sh.module("A4", "DS3231 RTC", 322, ey, 30,
              left=[("SCL", "SCL", "I2C0_SCL", "in", "label"), ("SDA", "SDA", "I2C0_SDA", "in", "label"),
                    ("VCC", "VCC", "+3V3_P", ("sup", 2.3, 5.5), "label"), ("GND", "GND", GND, "gnd", "label")],
              spec="+ AT24C32, CR2032 holder",
              under=["0x68 (EEPROM 0x57)", "CR2032: remove charge resistor"])
    sh.module("J3", "Rain gauge", 378, ey, 28,
              # DFRobot rates the gauge "3.3-5.5 V": a 3.3 V supply means 3.3 V +/-5 %, so 3.135 V minimum
              left=[("1", "+", "+3V3_P", ("sup", 3.135, 5.5), "label"), ("2", "-", GND, "gnd", "label"),
                    ("3", "D/T", "I2C1_SDA", "in", "label"), ("4", "C/R", "I2C1_SCL", "in", "label")],
              spec="SEN0575, I2C mode", group="Connectors", under=["0x1D, switch on I2C"])

    # PCA9685, J4 harness and the LED sub-board
    py0 = 96
    p, ph = sh.module("A5", "PCA9685 LED driver", 262, py0, 38,
                      left=[("GND", "GND", GND, "gnd", "label"), ("OE", "OE", GND, "pas", "label"),
                            ("SCL", "SCL", "I2C1_SCL", "in", "label"), ("SDA", "SDA", "I2C1_SDA", "in", "label"),
                            ("VCC", "VCC", "+3V3_P", ("sup", 2.3, 5.5), "label"), ("V+", "V+", NC, "nc", "label")],
                      right=[("CH%d" % c, "CH%d" % c, "LED_CH%d" % c, "pas", "wire") for c in range(5)],
                      spec="16-ch PWM, I2C 0x40, CH5-15 unused",
                      under=["outputs sink the LED current (5.5 V tolerant)"])
    j4, j4h = sh.module("J4", "LED harness", 330, py0, 22,
                        left=[("%d" % (c + 1), "CH%d" % c, "LED_CH%d" % c, "pas", "wire") for c in range(5)] +
                        [("6", "5V", "+5V", "pas", "label")],
                        spec="1 x 6, to the panel", group="Connectors")
    for c in range(5):
        sh.wire("LED_CH%d" % c, p["CH%d" % c], j4["%d" % (c + 1)])
    zx, zy = 262, 147
    sh.zone(zx, zy, 146, 36, "LED sub-board on the panel, through J4: anode to 5 V, cathode to the channel")
    for c, (colour, panel, rv, dref, rref) in enumerate((("green", "NODE B", "220 R", "D11", "R11"),
                                                   ("red", "FAULT", "330 R", "D12", "R12"),
                                                   ("blue", "NODE A", "220 R", "D13", "R13"),
                                                   ("white", "NODE C", "330 R", "D14", "R14"),
                                                   ("yellow", "ATTENTION", "330 R", "D15", "R15"))):
        x0 = zx + 30
        y0 = zy + 9.5 + c * 5.5
        sh.label(x0, y0, "+5V", "L")
        k = sh.two("R", rref, rv, x0, y0, "R", "+5V", "LED%d_A" % c, "Resistor", L=8, side="none")
        sh.wire("LED%d_A" % c, k, (k[0] + 2, y0))
        k2 = sh.two("LED", dref, colour, k[0] + 2, y0, "R", "LED%d_A" % c, "LED_CH%d" % c, "LED 5 mm",
                    group="Indicators", L=8, pins=("A", "K"), side="none")
        sh.label(k2[0], y0, "LED_CH%d" % c, "R")
        sh.text(k2[0] + 20, y0 + 0.7, "%s %s  ·  %s %s, panel label %s" % (rref, rv, dref, colour, panel), size=1.85)

    # HMI connector
    sh.module("J5", "HMI link", 216, 140, 24,
              right=[("1", "5V", "+5V_HMI", "pas", "label"), ("2", "GND", GND, "gnd", "label"),
                     ("3", "TX", "PILINK_TX", "pas", "label"), ("4", "RX", "PILINK_RX", "pas", "label")],
              spec="1 x 4, to the Pico (RC-03)", group="Connectors", under=["UART2 115200 8N1"])

    # power
    py = 216
    sh.zone(12, py - 28, 396, 42, "POWER   12.8 V LiFePO4 -> fused, isolated, protected 12 V -> 5.10 V rail -> "
                                  "ESP32 VIN, HMI, 3.3 V peripheral rail")
    b, bh = sh.module("J1", "Battery", 16, py - HEAD, 22,
                      right=[("1", "+", "+12V", "src", "wire"), ("2", "-", GND, "gnd", "label")],
                      spec="LiFePO4, 2-pole locking", group="Connectors")
    x = b["1"][0]
    sh.wire("+12V", b["1"], (x + 3, py))
    k = sh.two("F", "F1", "2 A slow", x + 3, py, "R", "+12V", "+12V_FU", "Fuse with holder", group="Power")
    sh.wire("+12V_FU", k, (k[0] + 8, py))
    sh.testpoint("TP1", k[0] + 4, py, "+12V_FU", "U")
    k = sh.two("SW", "SW1", "isolator 3 A", k[0] + 8, py, "R", "+12V_FU", "+12V_SW", "Isolator switch (panel)",
               group="Power")
    sh.wire("+12V_SW", k, (k[0] + 3, py))
    k = sh.two("DS", "D1", "SS54", k[0] + 3, py, "R", "+12V_SW", "+12V_P", "Schottky diode 40 V 5 A (reverse polarity)",
               group="Power", pins=("A", "K"))
    n12 = k[0] + 5
    u, uh = buck(sh, "U1", "Buck 12 V -> 5 V", ">= 3 A, set 5.10 V", n12 + 48, py - HEAD, "+12V_P", "+5V")
    sh.wire("+12V_P", k, u["IN+"])
    shunt(sh, "TVS", "TVS1", "SMBJ15A", n12 + 4, py, "+12V_P", "TVS diode 15 V 600 W", diode=True, L=8)
    shunt(sh, "CP", "C1", "470 uF 25 V", n12 + 18, py, "+12V_P", "Capacitor, electrolytic", L=8)
    n5 = u["OUT+"][0] + 8
    bus_x = n5 + 22
    sh.wire("+5V", u["OUT+"], (bus_x, py))
    shunt(sh, "TVS", "TVS2", "SMBJ5.0A", n5, py, "+5V", "TVS diode 5 V 600 W", diode=True, L=8)
    sh.testpoint("TP2", n5 + 12, py, "+5V", "U")
    sh.wire("+5V", (n5 + 17, py), (n5 + 17, py - 8))
    sh.label(n5 + 17, py - 8, "+5V", "U")
    # two diode branches from the +5V bus: ESP32 VIN (upper) and the HMI (main row)
    yb = py - 16
    sh.wire("+5V", (bus_x, yb), (bus_x, py))
    sh.wire("+5V", (bus_x, yb), (bus_x + 4, yb))
    k = sh.two("DS", "D2", "SS14", bus_x + 4, yb, "R", "+5V", "+5V_ESP", "Schottky diode 40 V 1 A",
               group="Power", pins=("A", "K"))
    sh.wire("+5V_ESP", k, (k[0] + 32, yb))
    shunt(sh, "CP", "C2", "100 uF 10 V", k[0] + 6, yb, "+5V_ESP", "Capacitor, electrolytic", L=7)
    shunt(sh, "C", "C6", "100 nF", k[0] + 22, yb, "+5V_ESP", "Capacitor, ceramic X7R", L=7)
    sh.label(k[0] + 32, yb, "+5V_ESP", "R")
    sh.text(k[0] + 50, yb + 0.7, "to A1 VIN", size=1.8, fill=COL["dim"], italic=True)
    sh.wire("+5V", (bus_x, py), (bus_x + 4, py))
    k = sh.two("DS", "D3", "SS14", bus_x + 4, py, "R", "+5V", "+5V_HMI", "Schottky diode 40 V 1 A", group="Power",
               pins=("A", "K"))
    sh.wire("+5V_HMI", k, (k[0] + 22, py))
    shunt(sh, "CP", "C4", "100 uF 10 V", k[0] + 6, py, "+5V_HMI", "Capacitor, electrolytic", L=7)
    sh.label(k[0] + 22, py, "+5V_HMI", "R")
    sh.text(k[0] + 40, py + 0.7, "to J5 pin 1", size=1.8, fill=COL["dim"], italic=True)
    ux = 318
    u2, u2h = buck(sh, "U2", "Buck 5 V -> 3.3 V", ">= 1 A, 3.3 V out", ux, py - HEAD - 6, "+5V", "+3V3_P",
                   vin=(4.5, 18.0))
    sh.label(u2["IN+"][0], u2["IN+"][1], "+5V", "L")
    sh.wire("+3V3_P", u2["OUT+"], (u2["OUT+"][0] + 12, u2["OUT+"][1]))
    sh.testpoint("TP3", u2["OUT+"][0] + 5, u2["OUT+"][1], "+3V3_P", "U")
    sh.label(u2["OUT+"][0] + 12, u2["OUT+"][1], "+3V3_P", "R")
    sh.testpoint("TP4", 300, py - 6, GND, "U")
    sh.label(300, py - 6, GND, "D")

    sh.notes(12, 236, 246, [
        "Labels with the same name are connected. Rails: +12V_P protected battery; +5V buck U1 at 5.10 V; +5V_ESP "
        "(ESP32 VIN) and +5V_HMI (Pico VSYS, display) each behind a Schottky so a USB cable can not back-feed the rail; "
        "+3V3_P peripheral rail from U2.",
        "3.3 V parts only on +3V3_P: LoRa, BMP280 (3.6 V max), DS3231 and PCA9685 logic (their I2C pull-ups follow "
        "VCC, so 5 V there would put 5 V on the bus). The SD module and the LEDs use +5V.",
        "Two I2C buses: I2C-0 (BMP280, RTC) and I2C-1 (PCA9685, rain gauge, whose cable runs outdoors).",
        "LEDs are sink-wired: the firmware drives push-pull outputs with LED_COMMON_ANODE 1. If red or yellow glow "
        "faintly when off, open-drain mode removes it.",
        "Star ground at the U1 output negative. Fuse F1 within 15 cm of the battery.",
        "Spare GPIO: 25, 36, 39 (36/39 input-only). Never use 0, 2, 12, 15 (strapping), 6-11 (flash), 1/3 (USB).",
    ])
    return sh, D


# ───────────────────────────────────────── RC-03 HMI ─────────────────────────────────────────
def sheet_hmi():
    D = Design("HMI", "PRAGYA operator display")
    sh = Sheet("RC-03", "PRAGYA HMI - Pico 2 W and touch display", 4, D)
    sh.text(14, 19, "PRAGYA HMI  ·  OPERATOR DISPLAY (NODE B LID)", size=5.0, weight="bold")
    sh.text(14, 24.5, "Raspberry Pi Pico 2 W driving a 3.5\" ILI9486 parallel TFT with resistive touch; linked to "
                      "Node B over UART (J5 on RC-02). Pins as in AgroSmart_PicoHMI/README.md.",
            size=2.25, fill=COL["dim"])
    y0 = 50
    pico_right = [("GP12", "GP12  (16)", "LCD_RST"), ("GP13", "GP13  (17)", "LCD_CS"), ("GP26", "GP26  (31)", "LCD_RS"),
                  ("GP11", "GP11  (15)", "LCD_WR"), ("GP10", "GP10  (14)", "LCD_RD"), ("GP0", "GP0  (1)", "LCD_D0"),
                  ("GP27", "GP27  (32)", "LCD_D1"), ("GP2", "GP2  (4)", "LCD_D2"), ("GP3", "GP3  (5)", "LCD_D3"),
                  ("GP4", "GP4  (6)", "LCD_D4"), ("GP5", "GP5  (7)", "LCD_D5"), ("GP6", "GP6  (9)", "LCD_D6"),
                  ("GP28", "GP28  (34)", "LCD_D7")]
    left = [("VSYS", "VSYS  (39)", "+5V_HMI", ("sup", 1.8, 5.5), "wire"), ("GND", "GND  (38)", GND, "gnd", "wire"),
            ("GP9", "GP9 RX  (12)", "PILINK_TX", "io33", "wire"), ("GP8", "GP8 TX  (11)", "PILINK_RX", "io33", "wire")]
    pc, pch = sh.module("A1", "Raspberry Pi Pico 2 W", 170, y0, 50, left=left,
                        right=[(pid, lab, net, "io33", "wire") for pid, lab, net in pico_right],
                        spec="RP2350 + CYW43439; (n) = physical pin",
                        under=["Free: GP1, GP7, GP14-GP22", "Never GP23, GP24, GP25, GP29 (Wi-Fi chip)"])
    tft_left = [(net, net.replace("LCD_", ""), net, "in", "wire") for _, _, net in pico_right]
    tft_left[2] = ("LCD_RS", "RS  (touch A)", "LCD_RS", "in", "wire")
    tft_left[3] = ("LCD_WR", "WR  (touch B)", "LCD_WR", "in", "wire")
    tft_left[11] = ("LCD_D6", "D6  (touch A)", "LCD_D6", "in", "wire")
    tft_left[12] = ("LCD_D7", "D7  (touch B)", "LCD_D7", "in", "wire")
    tft_left += [None, ("5V", "5V", "+5V_HMI", ("sup", 4.5, 5.5), "label"), ("GND", "GND", GND, "gnd", "label")]
    t, th = sh.module("A2", "3.5\" TFT 480 x 320", 290, y0, 50, left=tft_left,
                      spec="ILI9486, 8-bit parallel, resistive touch",
                      under=["shield pins not listed are not connected",
                             "touch plates share RS + D6 and WR + D7"])
    for pid, _, net in pico_right:
        sh.wire(net, pc[pid], t[net])
    j, jh = sh.module("J1", "Link from Node B", 70, y0, 34,
                      right=[("1", "5V", "+5V_HMI", "pas", "wire"), ("2", "GND", GND, "gnd", "wire"),
                             ("3", "TX", "PILINK_TX", "pas", "wire"), ("4", "RX", "PILINK_RX", "pas", "wire")],
                      spec="1 x 4, cable to J5 on RC-02", group="Connectors",
                      under=["TX = ESP32 GPIO 17 -> Pico RX", "RX = ESP32 GPIO 16 <- Pico TX"])
    sh.wire("+5V_HMI", j["1"], pc["VSYS"])
    sh.wire(GND, j["2"], pc["GND"])
    sh.wire("PILINK_TX", j["3"], pc["GP9"])
    sh.wire("PILINK_RX", j["4"], pc["GP8"])
    sh.wire("+5V_HMI", (j["1"][0] + 10, j["1"][1]), (j["1"][0] + 10, j["1"][1] - 8))
    sh.label(j["1"][0] + 10, j["1"][1] - 8, "+5V_HMI", "U")
    sh.notes(12, 196, 246, [
        "+5V_HMI comes from Node B through D3 (RC-02), so the Pico's own USB port and the Node B rail can not back-feed "
        "each other. The display's 5V pin takes the same rail (not the Pico VBUS, which is live only with USB).",
        "UART1 of the Pico at 115200 baud, 8N1. Keep the cable short (under 1 m) and twist TX/RX each with a ground.",
        "The resistive touch plates sit on the display lines RS + D6 and WR + D7; RS and D7 must stay on the analog "
        "pins GP26 and GP28.",
        "All grounds common: the J1 cable ground is the only ground path to Node B.",
    ])
    return sh, D


# ───────────────────────────────────────── RC-04 Node C ─────────────────────────────────────────
def sheet_node_c():
    D = Design("C", "Node C water controller", read_pins("C"))
    sh = Sheet("RC-04", "Node C - water controller", 5, D)
    sh.text(14, 19, "NODE C  ·  WATER CONTROLLER", size=5.0, weight="bold")
    sh.text(14, 24.5, "Pump and valve relays, pump current (ACS712), flow meter, battery voltage (INA219), LoRa to Node B; "
                      "12 V battery. GPIO numbers are read from AgroSmart_NodeC/pins.h.", size=2.25, fill=COL["dim"])
    ey = 46
    lnet = {"SCK": "LORA_SCK", "MISO": "LORA_MISO", "MOSI": "LORA_MOSI", "NSS": "LORA_NSS", "RST": "LORA_RST",
            "DIO0": "LORA_DIO0"}
    lmac = {"SCK": "LORA_SCK_PIN", "MISO": "LORA_MISO_PIN", "MOSI": "LORA_MOSI_PIN", "NSS": "LORA_SS_PIN",
            "RST": "LORA_RST_PIN", "DIO0": "LORA_DIO0_PIN"}
    order = ["SCK", "MISO", "MOSI", "NSS", "RST", "DIO0"]
    left = [(lmac[p], lnet[p], "wire") for p in order] + [None, None, None,
                                                           ("LED_RX_PIN", "LED_RX", "wire"),
                                                           ("LED_PUMP_PIN", "LED_PUMP", "wire")]
    right = [("PUMP_RELAY_PIN", "RELAY_PUMP", "wire"), ("VALVE_ZONE_1_PIN", "RELAY_VALVE", "wire"),
             ("VALVE_ZONE_2_PIN", NC, "label"), None,
             ("ACS712_PIN", "ACS_SENSE", "wire"), None, None, None,
             ("FLOW_PULSE_PIN", "FLOW_SENSE", "wire"), None, None, None,
             ("INA219_SDA_PIN", "I2C_SDA", "label"), ("INA219_SCL_PIN", "I2C_SCL", "label"), None,
             ("VIN", "+5V_ESP", "label"), ("3V3", "+3V3", "label"), ("GND", GND, "label")]
    e, eh = esp32(sh, 168, ey, left, right)
    sh.text(gpio(sh, e, "VALVE_ZONE_2_PIN")[0] + 7, gpio(sh, e, "VALVE_ZONE_2_PIN")[1] + 0.8,
            "reserved: second valve relay (not fitted)", size=1.75, fill=COL["nc"], italic=True)

    l, lh = lora(sh, 62, ey, lnet, "+3V3")
    for p in order:
        sh.wire(lnet[p], l[p], gpio(sh, e, lmac[p]))
    decaps(sh, 26, ey + 30, "+3V3", [("C5", "100 uF 10 V", "CP", "Capacitor, electrolytic", False),
                                      ("C6", "100 nF", "C", "Capacitor, ceramic X7R", True)],
           caption="at the A2 VCC pin")
    led_chain(sh, gpio(sh, e, "LED_RX_PIN"), "LED_RX", "R7", "220 R", "D7", "radio RX", direction="L", rec=True)
    led_chain(sh, gpio(sh, e, "LED_PUMP_PIN"), "LED_PUMP", "R8", "220 R", "D8", "pump ON", direction="L", rec=True)

    # relay board
    kx = 290
    k1, k1h = sh.module("K1", "2-channel relay module", kx, ey, 36,
                        left=[("IN1", "IN1", "RELAY_PUMP", "in", "wire"), ("IN2", "IN2", "RELAY_VALVE", "in", "wire"),
                              None, ("VCC", "VCC", "+3V3", ("sup", 3.0, 5.5), "label"),
                              ("GND", "GND", GND, "gnd", "label"), ("JDVCC", "JD-VCC", "+5V", ("sup", 4.75, 5.25), "label")],
                        right=[("COM1", "COM1", "+12V_SW", "pas", "label"), ("NO1", "NO1", "PUMP_RELAY_OUT", "pas", "wire"),
                               ("NC1", "NC1", NC, "nc", "label"), ("COM2", "COM2", "+12V_SW", "pas", "label"),
                               ("NO2", "NO2", "VALVE_P", "pas", "wire"), ("NC2", "NC2", NC, "nc", "label")],
                        spec="opto-isolated, active-LOW, 5 V coils",
                        under=["JD-VCC jumper REMOVED", "loads on COM / NO only"])
    sh.wire("RELAY_PUMP", gpio(sh, e, "PUMP_RELAY_PIN"), k1["IN1"])
    sh.wire("RELAY_VALVE", gpio(sh, e, "VALVE_ZONE_1_PIN"), k1["IN2"])
    # valve
    vx = k1["NO2"][0] + 22
    vy = k1["NO2"][1]
    sh.wire("VALVE_P", k1["NO2"], (vx + 9, vy))
    sh.two("SOL", "SV1", "12 V valve", vx, vy, "D", "VALVE_P", GND, "Solenoid valve 12 V", group="Loads", L=12, side="L")
    sh.wire(GND, (vx, vy + 12), (vx + 9, vy + 12))
    sh.two("D", "D4", "1N4007", vx + 9, vy + 12, "U", GND, "VALVE_P", "Rectifier diode 1 A 1000 V (flyback)",
           group="Power", L=12, pins=("A", "K"))
    sh.label(vx + 9, vy + 12, GND, "D")
    # pump through the current sensor
    ax0 = 340
    a3, a3h = sh.module("A3", "ACS712-30A", ax0, 108, 30,
                        left=[("VCC", "VCC", "+5V", ("sup", 4.5, 5.5), "label"), ("GND", "GND", GND, "gnd", "label"),
                              ("OUT", "OUT", "ACS_OUT", "o5", "label")],
                        right=[("IP+", "IP+", "PUMP_RELAY_OUT", "pas", "wire"), ("IP-", "IP-", "PUMP_P", "pas", "wire")],
                        spec="66 mV/A, zero at VCC/2")
    px = a3["IP+"][0] + 9
    sh.wire("PUMP_RELAY_OUT", k1["NO1"], (px, k1["NO1"][1]), (px, a3["IP+"][1]), a3["IP+"])
    mxp = a3["IP-"][0] + 4
    sh.wire("PUMP_P", a3["IP-"], (mxp, a3["IP-"][1]), (mxp, 136))
    sh.two("M", "M1", "12 V 3.5 A", mxp, 136, "D", "PUMP_P", GND, "DC pump 12 V", group="Loads", L=12, side="L")
    motor_letter(sh, mxp, 142)
    sh.wire("PUMP_P", (mxp, 136), (mxp + 10, 136))
    sh.two("D", "D3", "1N4007", mxp + 10, 148, "U", GND, "PUMP_P", "Rectifier diode 1 A 1000 V (flyback)",
           group="Power", L=12, pins=("A", "K"))
    sh.wire(GND, (mxp, 148), (mxp + 10, 148))
    sh.label(mxp + 10, 148, GND, "D")
    sh.text(mxp - 30, 159.5, "D3 / D4 at the loads, stripe (cathode) to +", size=1.8, fill=COL["rec"], weight="bold")

    # current sense divider
    ay = gpio(sh, e, "ACS712_PIN")[1]
    nx = 230
    sh.wire("ACS_SENSE", gpio(sh, e, "ACS712_PIN"), (nx + 6, ay))
    k = sh.two("R", "R1", "10 k 1%", nx + 6, ay, "R", "ACS_SENSE", "ACS_OUT", "Resistor", rec=True)
    sh.wire("ACS_OUT", k, (k[0] + 4, ay))
    sh.label(k[0] + 4, ay, "ACS_OUT", "R")
    sh.two("R", "R2", "12 k 1%", nx, ay, "D", "ACS_SENSE", GND, "Resistor", L=9, side="R", rec=True)
    sh.label(nx, ay + 9, GND, "D")
    # flow divider + filter
    fy = gpio(sh, e, "FLOW_PULSE_PIN")[1]
    sh.wire("FLOW_SENSE", gpio(sh, e, "FLOW_PULSE_PIN"), (nx + 22, fy))
    k = sh.two("R", "R3", "6.8 k 1%", nx + 22, fy, "R", "FLOW_SENSE", "FLOW_SIG", "Resistor", rec=True)
    sh.wire("FLOW_SIG", k, (k[0] + 4, fy))
    sh.label(k[0] + 4, fy, "FLOW_SIG", "R")
    sh.two("R", "R4", "11 k 1%", nx, fy, "D", "FLOW_SENSE", GND, "Resistor", L=9, side="R", rec=True)
    sh.label(nx, fy + 9, GND, "D")
    sh.two("C", "C7", "100 nF", nx + 14, fy, "D", "FLOW_SENSE", GND, "Capacitor, ceramic X7R", L=9, side="R")
    sh.label(nx + 14, fy + 9, GND, "D")

    # flow meter connector, INA219
    sh.module("J3", "Flow meter", 96, 122, 28,
              right=[("1", "red", "+5V", ("sup", 4.5, 18.0), "label"), ("2", "black", GND, "gnd", "label"),
                     ("3", "yellow", "FLOW_SIG", "o5", "label")],
              spec="YF-S201, 3-pole", group="Connectors", under=["450 pulses per litre (calibrate)"])
    sh.module("A4", "INA219 module", 258, 118, 30,
              left=[("SDA", "SDA", "I2C_SDA", "in", "label"), ("SCL", "SCL", "I2C_SCL", "in", "label"),
                    ("VCC", "VCC", "+3V3", ("sup", 3.0, 5.5), "label"), ("GND", "GND", GND, "gnd", "label")],
              right=[("VIN+", "Vin+", "+12V_SW", "pas", "label"), ("VIN-", "Vin-", "+12V_SW", "pas", "label")],
              spec="I2C 0x40, bus voltage only", under=["Vin+ and Vin- both on +12V_SW"])

    # power
    py = 194
    sh.zone(12, py - 20, 396, 34, "POWER   12 V battery -> 7.5 A fuse -> E-stop -> +12V_SW (relay contacts, INA219) "
                                  "-> protected buck feed -> 5.10 V")
    b, bh = sh.module("J1", "Battery", 18, py - HEAD, 22,
                      right=[("1", "+", "+12V", "src", "wire"), ("2", "-", GND, "gnd", "label")],
                      spec="12 V, 2-pole, 10 A", group="Connectors")
    x = b["1"][0]
    sh.wire("+12V", b["1"], (x + 3, py))
    k = sh.two("F", "F1", "7.5 A slow", x + 3, py, "R", "+12V", "+12V_FU", "Fuse with holder", group="Power")
    sh.wire("+12V_FU", k, (k[0] + 4, py))
    k = sh.two("ESTOP", "S1", "E-stop NC", k[0] + 4, py, "R", "+12V_FU", "+12V_SW",
               "Emergency stop, latching, NC (panel)", group="Power", L=12, side="B")
    nsw = k[0] + 6
    sh.wire("+12V_SW", k, (nsw + 40, py))
    sh.wire("+12V_SW", (nsw, py), (nsw, py - 8))
    sh.label(nsw, py - 8, "+12V_SW", "U")
    sh.testpoint("TP1", nsw + 6, py, "+12V_SW", "U")
    shunt(sh, "TVS", "TVS1", "SMBJ15A", nsw + 12, py, "+12V_SW", "TVS diode 15 V 600 W", rec=True, diode=True)
    shunt(sh, "CP", "C1", "470 uF 25 V", nsw + 26, py, "+12V_SW", "Capacitor, electrolytic", rec=True)
    k = sh.two("DS", "D1", "SS34", nsw + 40, py, "R", "+12V_SW", "+12V_F", "Schottky diode 40 V 3 A (buck feed)",
               group="Power", rec=True, pins=("A", "K"))
    u, uh = buck(sh, "U1", "Buck 12 V -> 5 V", "LM2596 module, set 5.10 V", k[0] + 30, py - HEAD, "+12V_F", "+5V",
                 rec=True)
    sh.wire("+12V_F", k, u["IN+"])
    shunt(sh, "C", "C8", "100 nF", k[0] + 6, py, "+12V_F", "Capacitor, ceramic X7R", rec=True)
    n5 = u["OUT+"][0] + 8
    sh.wire("+5V", u["OUT+"], (n5 + 22, py))
    sh.wire("+5V", (n5, py), (n5, py - 8))
    sh.label(n5, py - 8, "+5V", "U")
    sh.testpoint("TP2", n5 + 6, py, "+5V", "U")
    shunt(sh, "TVS", "TVS2", "SMBJ5.0A", n5 + 12, py, "+5V", "TVS diode 5 V 600 W", rec=True, diode=True)
    k = sh.two("DS", "D2", "SS14", n5 + 22, py, "R", "+5V", "+5V_ESP", "Schottky diode 40 V 1 A (USB back-feed)",
               group="Power", rec=True, pins=("A", "K"))
    sh.wire("+5V_ESP", k, (k[0] + 30, py))
    shunt(sh, "CP", "C2", "100 uF 10 V", k[0] + 6, py, "+5V_ESP", "Capacitor, electrolytic", rec=True)
    shunt(sh, "C", "C3", "100 nF", k[0] + 21, py, "+5V_ESP", "Capacitor, ceramic X7R", rec=True)
    sh.label(k[0] + 30, py, "+5V_ESP", "R")
    tx = k[0] + 62
    sh.testpoint("TP3", tx, py, "+3V3", "U")
    sh.label(tx, py, "+3V3", "D")
    sh.testpoint("TP4", tx + 14, py, GND, "U")
    sh.label(tx + 14, py, GND, "D")

    sh.notes(12, 232, 246, [
        "Labels with the same name are connected. +12V_SW: battery after the 7.5 A fuse and the E-stop (relay "
        "contacts, INA219). +5V: buck U1 at 5.10 V (relay coils, ACS712, flow meter). +3V3: the DevKit's 3V3 pin.",
        "Pump path: +12V_SW -> K1 COM1/NO1 -> ACS712 IP+ -> IP- -> M1. Only the pump current passes the ACS712. Size "
        "copper for the 7.5 A fuse: about 5 mm on 1 oz outer layers (IPC-2221, 10 C rise) or 18 AWG wire.",
        "Dividers: ACS712 10 k / 12 k = 0.545 (bench 9.76 k / 11.65 k = 0.544, DIVIDER_SCALE in config.h: set it to the "
        "measured ratio of the fitted parts). Flow 6.8 k / 11 k = 0.618 (bench 7.03 k / 11.57 k).",
        "E-stop S1 cuts everything, ESP32 included; it is the stop that works when the firmware does not.",
        "Star ground at the U1 output negative; pump and valve returns run to it on their own wires, never through "
        "signal ground.",
        "Orange: added or changed for the PCB; not in the current wiring documents (divider values in standard E24 "
        "steps, LED resistors, protection, buck set to 5.10 V for the D2 drop). The rest follows "
        "docs/hardware/node-c-wiring-and-safety.md.",
    ])
    return sh, D


# ───────────────────────────────────────── RC-00 system ─────────────────────────────────────────
def sheet_system():
    sh = Sheet("RC-00", "System overview", 1, None)
    sh.text(14, 19, "SRIJAN · AGROSMART  ·  SYSTEM OVERVIEW", size=5.0, weight="bold")
    sh.text(14, 24.5, "Three ESP32 nodes and an operator display. Each block names its reference sheet; "
                      "every connection between boxes is wireless except the HMI cable.", size=2.25, fill=COL["dim"])

    def block(x, y, w, h, title, sheet, lines, fill):
        sh.rect(x, y, w, h, fill=fill, stroke="#37474f", sw=0.45, rx=2)
        sh.text(x + 3, y + 6.2, title, size=3.2, weight="bold")
        sh.text(x + w - 3, y + 6.2, sheet, size=2.3, anchor="end", fill="#546e7a", weight="bold")
        sh.line(x, y + 9, x + w, y + 9, stroke="#90a4ae", sw=0.3)
        for i, t in enumerate(lines):
            sh.text(x + 3, y + 14 + i * 3.6, t, size=2.15, fill="#263238")
    block(20, 66, 104, 58, "NODE A  ·  Field sensor", "RC-01", [
        "ESP32-WROOM-32 (DevKit V1)",
        "Ra-02 LoRa 433 MHz (SPI)",
        "MAX485 RS-485 -> 7-in-1 soil probe",
        "   moisture, temperature, EC, pH, N, P, K",
        "   Modbus RTU, 4800 baud",
        "GPS NEO-6M / M8N (UART1): position, UTC",
        "Four status LEDs",
        "",
        "Power: 12 V battery -> fuse -> 5.10 V buck",
        "Probe on 12 V; ESP32 3.3 V regulator",
        "Sends one soil record every 60 s",
    ], "#e8f5e9")
    block(158, 66, 104, 58, "NODE B  ·  Gateway", "RC-02", [
        "ESP32-WROOM-32, FreeRTOS decision engine",
        "Ra-02 LoRa 433 MHz (VSPI)",
        "micro-SD log (HSPI)",
        "I2C-0: BMP280 air, DS3231 RTC",
        "I2C-1: PCA9685 (5 status LEDs), SEN0575 rain",
        "UART2 -> PRAGYA display",
        "Wi-Fi 2.4 GHz -> cloud",
        "",
        "Power: 12.8 V LiFePO4 12 Ah, solar charged",
        "5.10 V rail + separate 3.3 V peripheral rail",
        "",
    ], "#e3f2fd")
    block(296, 66, 104, 58, "NODE C  ·  Water controller", "RC-04", [
        "ESP32-WROOM-32 (DevKit V1)",
        "Ra-02 LoRa 433 MHz (SPI)",
        "2-channel relay: pump (12 V, 3.5 A), valve",
        "ACS712-30A pump current",
        "YF-S201 flow meter (450 pulses / L)",
        "INA219 battery voltage (I2C)",
        "Two status LEDs",
        "",
        "Power: 12 V battery -> 7.5 A fuse -> E-stop",
        "-> relay contacts; 5.10 V buck for logic",
        "Own limits: runtime, volume, dry run, jam",
    ], "#fff3e0")
    block(158, 160, 104, 32, "PRAGYA HMI  ·  Operator display", "RC-03", [
        "Raspberry Pi Pico 2 W",
        "3.5\" ILI9486 TFT, resistive touch",
        "IRRIGATE NOW, EMERGENCY STOP, STATUS",
        "Powered from Node B (+5V_HMI)",
    ], "#f3e5f5")
    sh.rect(178, 36, 64, 18, fill="#eceff1", stroke="#37474f", sw=0.45, rx=2)
    sh.text(210, 43.5, "Cloud database", size=3.0, anchor="middle", weight="bold")
    sh.text(210, 48.8, "Supabase (HTTPS)", size=2.2, anchor="middle", fill="#455a64")

    sh.arrow(124, 95, 158, 95)
    sh.text(141, 89.5, "LoRa 433 MHz", size=2.2, anchor="middle", weight="bold")
    sh.text(141, 100.5, "soil record", size=2.0, anchor="middle", fill="#455a64")
    sh.text(141, 103.3, "every 60 s", size=2.0, anchor="middle", fill="#455a64")
    sh.arrow(262, 95, 296, 95, both=True)
    sh.text(279, 89.5, "LoRa 433 MHz", size=2.2, anchor="middle", weight="bold")
    sh.text(279, 100.5, "command, ACK,", size=2.0, anchor="middle", fill="#455a64")
    sh.text(279, 103.3, "result, heartbeat", size=2.0, anchor="middle", fill="#455a64")
    sh.arrow(210, 124, 210, 160, both=True)
    sh.text(213, 140, "UART 115200 8N1, 4-wire cable", size=2.1, weight="bold")
    sh.text(213, 143, "J5 (RC-02) -> J1 (RC-03): 5 V, GND, TX, RX", size=2.0, fill="#455a64")
    sh.arrow(210, 66, 210, 54)
    sh.text(213, 61.5, "Wi-Fi 2.4 GHz: records, decisions, health", size=2.1, fill="#455a64")

    sh.notes(12, 206, 236, [
        "Every LoRa link uses the same radio settings on all three nodes (frequency, spreading factor, bandwidth, sync "
        "word in each node's config.h); optional SRIJAN link security (AES-GCM) authenticates every frame.",
        "Each node runs from its own battery; no wire joins the nodes, so their grounds are independent.",
        "Sheet RC-00 is a block diagram; sheets RC-01 to RC-04 are the circuits.",
    ], title="SYSTEM NOTES")
    return sh, None


# ───────────────────────────────────────── outputs ─────────────────────────────────────────
SHEETS = [("RC-00_system_overview.svg", sheet_system), ("RC-01_node_a.svg", sheet_node_a),
          ("RC-02_node_b.svg", sheet_node_b), ("RC-03_hmi.svg", sheet_hmi), ("RC-04_node_c.svg", sheet_node_c)]


def build():
    results = []
    for fname, fn in SHEETS:
        sh, D = fn()
        errs = sh.geo_check() if sh.segs or sh.anchors else []
        if D is not None:
            errs = D.check() + errs
        results.append((fname, sh, D, errs))
    return results


def net_sort_key(net):
    if net in RAILS:
        return (0, list(RAILS).index(net), net)
    if net == GND:
        return (1, 0, net)
    return (2, 0, net)


def readme(results):
    out = []
    w = out.append
    w("# Reference circuits\n")
    w("Module-level circuits of every SRIJAN node: the basis for a PCB layout. One sheet per node, with the parts, "
      "every connection and the protection around each supply. The sheets, the connection tables and the parts lists "
      "below are generated from the same model by `tools/gen_reference_circuits.py`, which also checks them "
      "(see [Checks](#checks)). Do not edit the SVG files by hand.\n")
    w("| Sheet | Content |")
    w("|---|---|")
    for fname, sh, D, errs in results:
        w("| [%s](%s) | %s |" % (sh.no, fname, sh.title))
    w("")
    w("## How to read the sheets\n")
    w("* **Net labels.** Two labels with the same name are one connection, exactly as if a wire joined them. Rails "
      "(red, bold) start with `+`; the ground symbol is `GND`.")
    w("* **Modules.** The ESP32 DevKit, LoRa, MAX485, GPS, SD, sensor and relay boards are drawn as modules with the "
      "pin names printed on them. On the PCB each sits on headers or a module footprint; check every footprint against "
      "the module in hand, because breakout boards of the same name differ in pin order.")
    w("* **Orange** marks a part or value added or changed for the PCB that is not in the current wiring documents "
      "(protection, decoupling, the Node A level shift, standard resistor values). Everything else follows "
      "[`docs/hardware`](../hardware/) and, for Node B, the perfboard design.")
    w("* **GPIO numbers** on the ESP32 symbols are read from each node's `pins.h`, so the sheet changes when the "
      "firmware pin map changes.\n")
    w("## Rails\n")
    w("| Rail | Nominal | Designed band | Where |")
    w("|---|---|---|---|")
    where = {
        "+12V": "battery positive at the connector", "+12V_FU": "after the fuse",
        "+12V_SW": "after the switch (Node C: after the E-stop: relay contacts, INA219)",
        "+12V_F": "protected feed after the reverse-polarity diode (Node A probe, buck inputs)",
        "+12V_P": "Node B protected 12 V (buck input)", "+5V": "buck output, set to 5.10 V",
        "+5V_ESP": "after a Schottky diode, to the ESP32 VIN pin", "+5V_HMI": "Node B, after a Schottky, to the display",
        "+3V3": "the ESP32 DevKit's own regulator (3V3 pin)", "+3V3_P": "Node B peripheral rail from buck U2",
    }
    for r, (nom, lo, hi) in RAILS.items():
        w("| `%s` | %.2f V | %.2f-%.2f V | %s |" % (r, nom, lo, hi, where[r]))
    w("")
    for fname, sh, D, errs in results:
        if D is None:
            continue
        w("## %s %s\n" % (sh.no, sh.title))
        w("![%s](%s)\n" % (sh.no, fname))
        w("### Connections\n")
        w("| Net | Connected pins |")
        w("|---|---|")
        for net in sorted(D.nets, key=net_sort_key):
            w("| `%s` | %s |" % (net, ", ".join(D.plabel(k) for k in D.nets[net])))
        ncs = [D.plabel(k) for k, n in D.pinnet.items() if n == NC]
        if ncs:
            w("| not connected | %s |" % ", ".join(ncs))
        w("")
        w("### Parts\n")
        w("| Ref | Part | Value / rating | Qty |")
        w("|---|---|---|---|")
        groups = OrderedDict()
        for ref, p in D.parts.items():
            key = (p["group"], p["name"], p["value"], p["rec"])
            groups.setdefault(key, []).append(ref)
        order = ["Modules", "Connectors", "Power", "Loads", "Passives", "Indicators", "RF", "Test points"]
        for key in sorted(groups, key=lambda k: (order.index(k[0]) if k[0] in order else 99, k[1], groups[k][0])):
            refs = groups[key]
            mark = " (rec.)" if key[3] else ""
            w("| %s | %s | %s%s | %d |" % (", ".join(refs), key[1], key[2], mark, len(refs)))
        w("")
    w("## PCB layout guidance\n")
    w("* **Ground.** One star point per board at the buck output negative. On a two-layer board, a solid ground "
      "pour on the bottom layer with the high-current returns (Node C pump and valve) routed on their own wide traces "
      "to the star point, not through the pour under the ESP32 and the analog dividers.")
    w("* **Current.** Node C: size the 12 V pump path for the 7.5 A fuse: about 5 mm on 1 oz outer copper for a "
      "10 C rise (IPC-2221), or 2 oz copper, or wire. Node A and Node B 12 V paths carry under 1 A.")
    w("* **RF.** Keep the ESP32 module's antenna at the board edge with no copper on any layer under it. Mount the "
      "Ra-02 near an edge with the u.FL pigtail running straight to a bulkhead SMA; never power a radio without its "
      "antenna.")
    w("* **Decoupling.** Each capacitor on the sheets sits at the pin it names, with short traces to ground.")
    w("* **Analog.** Node C divider resistors and C7 close to GPIO 34 / 35; keep relay and pump traces away from "
      "them.")
    w("* **Isolation.** Node C relay contacts and the 12 V load wiring on one side of the board, logic on the other.")
    w("* **Mechanical.** Screw terminals for every field wire (battery, probe, pump, valve, flow meter); locking "
      "headers for the panel harnesses; conformal coating for the field boxes, masking connectors, the SD slot, the "
      "BMP280 opening and the RF sockets.\n")
    w("## Checks\n")
    w("`python -I tools/gen_reference_circuits.py --check` runs these on every sheet (also in the host tests):\n")
    w("* ESP32 pin numbers come from the node's `pins.h`, and every `*_PIN` macro there appears on the sheet.")
    w("* Every pin is connected (or explicitly marked NC), no pin sits on two nets, every net has two or more pins.")
    w("* No net joins an output that can reach 5 V to a 3.3 V-only pin; no logic pin is tied to a rail.")
    w("* Every supply pin sits on a rail whose designed band is inside the pin's rated range (for example the MAX485 "
      "on +5V, 4.95-5.25 V, inside its 4.75-5.25 V).")
    w("* Drawing: no dangling wire end, no wire touching a pin or wire of another net, no pin without a wire or "
      "label.\n")
    w("Result of the last run:\n")
    w("| Sheet | Parts | Nets | Errors |")
    w("|---|---|---|---|")
    for fname, sh, D, errs in results:
        w("| %s | %s | %s | %d |" % (sh.no, len(D.parts) if D else "-", len(D.nets) if D else "-", len(errs)))
    w("")
    return "\n".join(out)


def main(argv):
    check_only = "--check" in argv
    results = build()
    total = 0
    for fname, sh, D, errs in results:
        total += len(errs)
        info = "%-28s %s" % (fname, "%d parts, %d nets" % (len(D.parts), len(D.nets)) if D else "block diagram")
        print("%s  %s" % (info, "OK" if not errs else "%d error(s)" % len(errs)))
        for e in errs:
            print("    - " + e)
    if not check_only:
        os.makedirs(OUT, exist_ok=True)
        for fname, sh, D, errs in results:
            with open(os.path.join(OUT, fname), "w", encoding="utf-8", newline="\n") as fh:
                fh.write(sh.svg())
        with open(os.path.join(OUT, "README.md"), "w", encoding="utf-8", newline="\n") as fh:
            fh.write(readme(results))
        print("wrote %d sheets and README.md to %s" % (len(results), os.path.relpath(OUT, ROOT)))
    print("%d error(s)" % total)
    return 1 if total else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
