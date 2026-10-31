"""
hmi_ui.py - the Node B operator screens (480 x 320 landscape) for the 3.5" parallel display.

No hardware imports: it draws through any object with width, height, fill_rect(x, y, w, h, c) and
text(s, x, y, fg, bg, size) - the real display (lcd.py) on the Pico, an image on a PC
(tools/render_hmi_screens.py). All data comes from hmi_model.Model.

Layout
    top bar   y   0-39   name (or DEMO), node A/B/C status chips, link / message, STOP (every page)
    content   y  40-275  one of six pages
    nav bar   y 276-319  HOME  SOIL  PUMP  AIR  SYS  FARM

Drawing is cached: every box and text field remembers what it last drew and is only redrawn when
its content changes, so the periodic refresh costs almost nothing.
"""

import hmi_model as M
from confirm import ConfirmGate


def rgb(r, g, b):
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)


BG = rgb(10, 20, 32)
BAR = rgb(4, 10, 18)
PANEL = rgb(22, 38, 56)
PANEL2 = rgb(34, 56, 80)
LINE = rgb(60, 88, 116)
TEXT = rgb(228, 236, 245)
MUTED = rgb(138, 160, 184)
DARK = rgb(8, 14, 20)
GREEN = rgb(44, 200, 120)
YELLOW = rgb(250, 192, 40)
RED = rgb(236, 64, 56)
BLUE = rgb(80, 156, 240)
GREY = rgb(100, 112, 124)
DEMO_BG = rgb(250, 140, 30)

LEVEL_COLOR = {M.OK: GREEN, M.WARN: YELLOW, M.FAULT: RED, M.UNKNOWN: GREY}
LEVEL_INK = {M.OK: DARK, M.WARN: DARK, M.FAULT: TEXT, M.UNKNOWN: TEXT}  # text on a level colour

W, H = 480, 320
TOP_H = 40
NAV_Y = 276
NAV_H = H - NAV_Y
CONTENT_Y = TOP_H
CONTENT_H = NAV_Y - TOP_H

TABS = (("HOME", "OVERVIEW"), ("SOIL", "NODE A"), ("PUMP", "NODE C"), ("AIR", "NODE B"),
        ("SYS", "NODE B"), ("FARM", "PROFILE"))
PAGE_HOME, PAGE_SOIL, PAGE_PUMP, PAGE_AIR, PAGE_SYS, PAGE_FARM = range(6)

SHORT = {"SENSOR FAULT": "SENSOR!", "LINK ERRORS": "LINK ERR", "LOW BATTERY": "LOW BATT",
         "FLOW FAULT": "FLOW ERR", "NO RESPONSE": "NO REPLY", "PUMP RUNNING": "PUMPING"}

IRRIGATE_CONFIRM_MS = 4000
TOAST_MS = 4000


def fit(s, n):
    """s cut to n characters, with '..' marking a cut."""
    if len(s) <= n:
        return s
    return s[:n - 2] + ".." if n >= 3 else s[:n]


class Screen:
    """Cached drawing on top of an lcd object."""

    def __init__(self, lcd):
        self.lcd = lcd
        self.items = {}  # key -> (state, (x, y, w, h))
        self.ops = 0  # number of lcd calls (for tests and tuning)

    def _drop_inside(self, x, y, w, h, keep):
        for k in list(self.items):
            if k == keep:
                continue
            ix, iy, iw, ih = self.items[k][1]
            if ix >= x and iy >= y and ix + iw <= x + w and iy + ih <= y + h:
                del self.items[k]

    def forget(self, y0, y1):
        """Forget everything drawn between y0 and y1 (the area is about to be cleared)."""
        for k in list(self.items):
            iy = self.items[k][1][1]
            if y0 <= iy < y1:
                del self.items[k]

    def box(self, x, y, w, h, c):
        key = ("b", x, y, w, h)
        it = self.items.get(key)
        if it is not None and it[0] == c:
            return
        self.lcd.fill_rect(x, y, w, h, c)
        self.ops += 1
        self._drop_inside(x, y, w, h, key)  # what was on top of it is gone
        self.items[key] = (c, (x, y, w, h))

    def text(self, x, y, w, s, fg, bg, size=2, align=0):
        """A text field of width w px: the field is cleared to bg and s drawn left (0), centred (1)
        or right (2). Too long a text is cut to fit."""
        cw = 8 * size
        s = fit(s, max(0, w // cw))
        key = ("t", x, y)
        state = (s, fg, bg, size, align, w)
        it = self.items.get(key)
        if it is not None and it[0] == state:
            return
        h = cw
        self.lcd.fill_rect(x, y, w, h, bg)
        tw = len(s) * cw
        tx = x if align == 0 else (x + (w - tw) // 2 if align == 1 else x + w - tw)
        if s:
            self.lcd.text(s, tx, y, fg, bg, size)
        self.ops += 2
        self.items[key] = (state, (x, y, w, h))

    def bar(self, x, y, w, h, frac, fg, bg):
        frac = 0.0 if frac is None or frac != frac else max(0.0, min(1.0, frac))
        fw = int(w * frac + 0.5)
        key = ("bar", x, y, w, h)
        state = (fw, fg, bg)
        it = self.items.get(key)
        if it is not None and it[0] == state:
            return
        if fw > 0:
            self.lcd.fill_rect(x, y, fw, h, fg)
        if fw < w:
            self.lcd.fill_rect(x + fw, y, w - fw, h, bg)
        self.ops += 2
        self._drop_inside(x, y, w, h, key)
        self.items[key] = (state, (x, y, w, h))

    def custom(self, key, state, bbox, draw):
        """An item drawn by draw(lcd) whenever state changes; bbox = (x, y, w, h) it covers."""
        it = self.items.get(key)
        if it is not None and it[0] == state:
            return
        draw(self.lcd)
        self.ops += 1
        self._drop_inside(bbox[0], bbox[1], bbox[2], bbox[3], key)
        self.items[key] = (state, bbox)

    def frame(self, x, y, w, h, c, t=2):
        self.box(x, y, w, t, c)
        self.box(x, y + h - t, w, t, c)
        self.box(x, y + t, t, h - 2 * t, c)
        self.box(x + w - t, y + t, t, h - 2 * t, c)


class HMI:
    def __init__(self, lcd, model, actions, ticks_diff, demo=None):
        """actions: dict of callables 'irrigate', 'stop', 'status' (each sends one command byte).
        demo: None, or an object with .phase_name() and .next_phase() (the simulator)."""
        self.scr = Screen(lcd)
        self.model = model
        self.actions = actions
        self.diff = ticks_diff
        self.demo = demo
        self.page = PAGE_HOME
        self.gate = ConfirmGate(IRRIGATE_CONFIRM_MS, ticks_diff)
        self.toast = None  # (text, level, shown_at_ms)
        self.buttons = []  # (x, y, w, h, callback)
        self._first = True

    # ── public ──────────────────────────────────────────────────────────────
    def render(self, now):
        s = self.scr
        if self._first:
            s.lcd.fill_rect(0, 0, W, H, BG)
            self._first = False
        self.buttons = []
        if self.toast is not None and self.diff(now, self.toast[2]) > TOAST_MS:
            self.toast = None
        self._top_bar(now)
        (self._home, self._soil, self._pump, self._air, self._sys, self._farm)[self.page](now)
        self._nav_bar(now)

    def touch(self, x, y, now):
        """A new press at screen position (x, y). Returns True if it hit a button."""
        for bx, by, bw, bh, cb in reversed(self.buttons):
            if bx <= x < bx + bw and by <= y < by + bh:
                cb(now)
                self.render(now)
                return True
        return False

    def show_page(self, page, now):
        if page != self.page:
            self.gate.cancel()  # leaving a page disarms IRRIGATE NOW
            self.page = page
            self.scr.forget(CONTENT_Y, NAV_Y)
            self.scr.lcd.fill_rect(0, CONTENT_Y, W, CONTENT_H, BG)
        self.render(now)

    def say(self, text, level, now):
        self.toast = (text, level, now)

    # ── actions ─────────────────────────────────────────────────────────────
    def _act_stop(self, now):
        self.gate.cancel()
        self.actions["stop"]()
        self.say("STOP SENT", M.FAULT, now)

    def _act_irrigate(self, now):
        if not self.model.link_ok(now):
            self.say("NO LINK", M.FAULT, now)
            return
        if self.gate.tap(now):
            self.actions["irrigate"]()
            self.say("IRRIGATE SENT", M.OK, now)

    def _act_reload(self, now):
        self.actions["status"]()
        self.say("REQUESTED", M.OK, now)

    def _act_demo(self, now):
        if self.demo is not None:
            self.demo.next_phase()
            self.say(fit(self.demo.phase_name(), 10), M.WARN, now)

    def _button(self, x, y, w, h, label, fg, bg, cb, size=2):
        s = self.scr
        s.box(x, y, w, h, bg)
        if bg in (PANEL, PANEL2, BAR):
            s.frame(x, y, w, h, fg, 2)
        s.text(x + 4, y + (h - 8 * size) // 2, w - 8, label, fg, bg, size, 1)
        self.buttons.append((x, y, w, h, cb))

    # ── frame ───────────────────────────────────────────────────────────────
    def _top_bar(self, now):
        s, m = self.scr, self.model
        s.box(0, 0, W, TOP_H, BAR)
        if self.demo is not None:
            s.box(6, 6, 96, 28, DEMO_BG)
            s.text(10, 12, 88, "DEMO", DARK, DEMO_BG, 2, 1)
            self.buttons.append((6, 6, 96, 28, self._act_demo))
        else:
            s.text(8, 12, 96, "PRAGYA", TEXT, BAR, 2)
        lvl = {"A": m.node_a(now)["level"], "B": m.node_b(now)["level"], "C": m.node_c(now)["level"]}
        if not m.link_ok(now):
            lvl = {"A": M.UNKNOWN, "B": m.link(now)[0], "C": M.UNKNOWN}
        for i, name in enumerate("ABC"):
            x = 110 + i * 32
            c = LEVEL_COLOR[lvl[name]]
            s.box(x, 6, 28, 28, c)
            s.text(x + 6, 12, 16, name, LEVEL_INK[lvl[name]], c, 2)
        if self.toast is not None:
            text, level = self.toast[0], self.toast[1]
        else:
            level, text = m.link(now)
        s.text(210, 12, 172, text, LEVEL_COLOR[level], BAR, 2, 1)
        self._button(388, 4, 88, 32, "STOP", TEXT, RED, self._act_stop)

    def _nav_bar(self, now):
        s, m = self.scr, self.model
        tw = W // len(TABS)
        live = m.link_ok(now)
        alert = {PAGE_SOIL: m.node_a(now)["level"], PAGE_PUMP: m.node_c(now)["level"],
                 PAGE_SYS: m.node_b(now)["level"]}
        for i, (label, caption) in enumerate(TABS):
            x = i * tw
            active = i == self.page
            bg = PANEL2 if active else BAR
            s.box(x, NAV_Y, tw, NAV_H, bg)
            s.box(x, NAV_Y, tw, 3, BLUE if active else LINE)
            lv = alert.get(i, M.OK) if live else M.OK
            s.box(x + tw - 12, NAV_Y + 4, 7, 7, LEVEL_COLOR[lv] if lv in (M.WARN, M.FAULT) else bg)
            s.text(x + 4, NAV_Y + 12, tw - 8, label, TEXT if active else MUTED, bg, 2, 1)
            s.text(x + 4, NAV_Y + 32, tw - 8, caption, BLUE if active else MUTED, bg, 1, 1)
            if i < len(TABS) - 1:
                s.box(x + tw - 1, NAV_Y + 8, 1, NAV_H - 16, LINE)
            self.buttons.append((x, NAV_Y, tw, NAV_H, lambda now, p=i: self.show_page(p, now)))

    def _title(self, title, level, state):
        s = self.scr
        s.text(8, 48, 322, title, TEXT, BG, 2)
        c = LEVEL_COLOR[level]
        s.box(338, 44, 136, 26, c)
        s.text(342, 49, 128, SHORT.get(state, state), LEVEL_INK[level], c, 2, 1)

    def _tile(self, x, y, w, h, label, value, unit, color=TEXT):
        s = self.scr
        s.box(x, y, w, h, PANEL)
        s.text(x + 8, y + 6, w - 16, label, MUTED, PANEL, 1)
        vw = min(len(value), (w - 16) // 16) * 16
        s.text(x + 8, y + 20, vw if vw else 16, value, color, PANEL, 2)
        s.text(x + 12 + vw, y + 28, max(8, w - 20 - vw), unit, MUTED, PANEL, 1)

    def _row(self, x, y, w, label, value, color=TEXT):
        s = self.scr
        s.text(x, y, w, label, MUTED, PANEL, 1)
        s.text(x, y + 10, w, value, color, PANEL, 2)

    # ── HOME ────────────────────────────────────────────────────────────────
    def _home(self, now):
        s, m = self.scr, self.model
        live = m.link_ok(now)
        a, b, c, irr = m.node_a(now), m.node_b(now), m.node_c(now), m.irrigation(now)
        a_stale = a["state"] in ("LOST", "NOT SEEN")
        c_stale = c["state"] in ("LOST", "NOT SEEN")
        cards = (
            ("NODE A", a, M.fmt(a["vwc"], 1, "%"), GREY if a_stale else LEVEL_COLOR[a["moisture_level"]],
             "soil moisture" + (" (last)" if a_stale and M.is_num(a["vwc"]) else ""),
             "seen %s  %s" % (M.fmt_age(a["seen_s"]), M.fmt(a["rssi"], 0, "dBm"))),
            ("NODE B", b, M.fmt(b["air_temp"], 1, "C"), TEXT, "air temperature",
             "wifi %s  sd %s" % (M.fmt(b.get("wifi_rssi"), 0) if b.get("wifi") else "OFF",
                                 M.fmt(b.get("sd_pct"), 0, "%"))),
            ("NODE C", c, M.fmt(c["battery_v"], 1, "V"), GREY if c_stale else (GREEN if c["battery_ok"] else YELLOW),
             "pump battery" + (" (last)" if c_stale and c["battery_v"] is not None else ""),
             "seen %s  %s" % (M.fmt_age(c["seen_s"]), M.fmt(c["rssi"], 0, "dBm"))),
        )
        for i, (name, node, big, big_c, caption, detail) in enumerate(cards):
            x, y, w = 6 + i * 159, 46, 150
            lv = node["level"] if live else M.UNKNOWN
            hc = LEVEL_COLOR[lv]
            s.box(x, y, w, 124, PANEL)
            s.box(x, y, w, 26, hc)
            s.text(x + 6, y + 5, w - 12, name, LEVEL_INK[lv], hc, 2)
            if not live:
                big, big_c = "--", GREY
            size = 3 if len(big) * 24 <= w - 12 else 2
            s.text(x + 6, y + 34, w - 12, big, big_c, PANEL, size)
            s.text(x + 6, y + 62, w - 12, caption, MUTED, PANEL, 1)
            s.text(x + 6, y + 76, w - 12, SHORT.get(node["state"], node["state"]) if live else "NO LINK",
                   hc, PANEL, 2)
            s.text(x + 6, y + 100, w - 12, detail if live else "", MUTED, PANEL, 1)
            s.text(x + 6, y + 112, w - 12, self._card_extra(i, node, irr, now) if live else "", MUTED, PANEL, 1)
        # decision banner
        y = 176
        lc = LEVEL_COLOR[irr["level"]] if live else GREY
        s.box(6, y, 468, 46, PANEL)
        s.box(6, y, 6, 46, lc)
        s.text(20, y + 5, 200, "IRRIGATION DECISION", MUTED, PANEL, 1)
        s.text(20, y + 20, 300, irr["headline"] if live else "--", lc, PANEL, 2)
        dose = M.fmt(irr["dose_l"], 1, " L") if live and (irr["required"] or irr["running"]) else ""
        s.text(330, y + 8, 136, dose, TEXT, PANEL, 2, 2)
        s.text(330, y + 30, 136, ("deficit " + M.fmt(irr["deficit_mm"], 1, "mm")) if live else "",
               MUTED, PANEL, 1, 2)
        # alarms
        y = 228
        al = m.alarms(now)
        s.box(6, y, 468, 46, PANEL)
        if not al:
            s.box(14, y + 8, 10, 10, GREEN)
            s.text(32, y + 5, 300, "NO ACTIVE ALARMS", GREEN, PANEL, 2)
            s.box(14, y + 30, 10, 10, PANEL)
            s.text(32, y + 27, 360, "", TEXT, PANEL, 2)
        else:
            for row in range(2):
                ry = y + 5 + row * 22
                if row < len(al):
                    lvl, txt = al[row]
                    s.box(14, ry + 3, 10, 10, LEVEL_COLOR[lvl])
                    s.text(32, ry, 360, txt, LEVEL_COLOR[lvl], PANEL, 2)
                else:
                    s.box(14, ry + 3, 10, 10, PANEL)
                    s.text(32, ry, 360, "", TEXT, PANEL, 2)
        more = len(al) - 2
        s.text(400, y + 27, 66, ("+%d" % more) if more > 0 else "", YELLOW, PANEL, 2, 2)

    def _card_extra(self, i, node, irr, now):
        if i == 0:
            return "data %s ago" % M.fmt_age(node["data_s"])
        if i == 1:
            return "up " + M.fmt_uptime(node["uptime_s"]) if "uptime_s" in node else ""
        if node["battery_ok"] is None:
            return ""
        return "battery gate open" if node["battery_ok"] else "battery gate CLOSED"

    # ── SOIL (Node A) ───────────────────────────────────────────────────────
    def _soil(self, now):
        s, m = self.scr, self.model
        a = m.node_a(now)
        live = m.link_ok(now)
        self._title("NODE A  FIELD SENSOR", a["level"] if live else M.UNKNOWN, a["state"] if live else "NO LINK")
        # moisture
        y = 78
        s.box(6, y, 468, 74, PANEL)
        s.text(14, y + 6, 200, "SOIL MOISTURE (VWC)", MUTED, PANEL, 1)
        a_stale = a["state"] in ("LOST", "NOT SEEN")
        mc = GREY if a_stale else LEVEL_COLOR[a["moisture_level"]]
        s.text(14, y + 22, 168, M.fmt(a["vwc"], 1, "%"), mc, PANEL, 4)
        bx, bw = 196, 270
        top = max(50.0, (a["fc"] or 0) * 1.25)
        s.bar(bx, y + 24, bw, 20, (a["vwc"] / top) if M.is_num(a["vwc"]) else 0.0, mc, PANEL2)
        marks = tuple((min(bx + int(bw * a[k] / top), bx + bw - 3), col)
                      for k, col in (("wp", RED), ("trigger", YELLOW), ("fc", GREEN)) if a[k] is not None)

        def draw_marks(lcd, marks=marks, mx=bx, my=y + 46, mw=bw):
            lcd.fill_rect(mx, my, mw, 6, PANEL)
            for px, col in marks:
                lcd.fill_rect(px, my, 3, 6, col)

        s.custom(("marks", bx, y + 46), marks, (bx, y + 46, bw, 6), draw_marks)
        legend = "WP %s  START %s  FC %s" % (M.fmt(a["wp"], 0), M.fmt(a["trigger"], 0), M.fmt(a["fc"], 0))
        s.text(bx, y + 56, bw, legend, MUTED, PANEL, 1)
        state = "last known value" if a_stale and M.is_num(a["vwc"]) else {
            M.OK: "moisture OK", M.WARN: "dry - irrigation due", M.FAULT: "below wilting point",
            M.UNKNOWN: "no reading"}[a["moisture_level"]]
        s.text(14, y + 60, 176, state, mc, PANEL, 1)
        # tiles
        tw = 152
        tiles = (("SOIL TEMP", M.fmt(a["soil_temp"], 1), "C"), ("EC", M.fmt(a["ec"], 0), "uS/cm"),
                 ("pH", M.fmt(a["ph"], 1), ""), ("NITROGEN", M.fmt(a["n"], 0), "mg/kg"),
                 ("PHOSPHORUS", M.fmt(a["p"], 0), "mg/kg"), ("POTASSIUM", M.fmt(a["k"], 0), "mg/kg"))
        for i, (lab, val, unit) in enumerate(tiles):
            self._tile(6 + (i % 3) * (tw + 6), 158 + (i // 3) * 54, tw, 50, lab, val, unit)
        # footer
        gps = ("GPS %.5f, %.5f" % (a["lat"], a["lon"])) if a["gps"] and M.is_num(a["lat"]) else "GPS NO FIX"
        foot = "%s   seen %s   %s" % (gps, M.fmt_age(a["seen_s"]), M.fmt(a["rssi"], 0, " dBm"))
        s.text(8, 266, 464, foot, MUTED if a["gps"] else YELLOW, BG, 1)

    # ── PUMP (Node C) ───────────────────────────────────────────────────────
    def _pump(self, now):
        s, m = self.scr, self.model
        c, irr = m.node_c(now), m.irrigation(now)
        live = m.link_ok(now)
        self._title("NODE C  PUMP CONTROL", c["level"] if live else M.UNKNOWN, c["state"] if live else "NO LINK")
        y = 76
        # left: pump and battery
        s.box(6, y, 228, 134, PANEL)
        s.text(14, y + 6, 212, "PUMP", MUTED, PANEL, 1)
        stale = c["state"] in ("LOST", "NOT SEEN")
        pump = "--" if not live else ("NO CONTACT" if stale else c["status_text"])
        s.text(14, y + 18, 212, pump, LEVEL_COLOR[c["level"]] if live else GREY, PANEL, 2)
        s.text(14, y + 44, 212, "BATTERY", MUTED, PANEL, 1)
        s.text(14, y + 56, 212, M.fmt(c["battery_v"], 2, " V") if live else "--",
               GREY if stale else (GREEN if c["battery_ok"] else YELLOW), PANEL, 3)
        if c["battery_ok"] is None or not live:
            gate = "--"
        elif stale:
            gate = "last known value"
        else:
            gate = "gate open" if c["battery_ok"] else "gate closed - irrigation held"
        s.text(14, y + 84, 212, gate, MUTED if c["battery_ok"] or stale else YELLOW, PANEL, 1)
        s.text(14, y + 100, 212, "RADIO LINK", MUTED, PANEL, 1)
        s.text(14, y + 112, 212, ("%s %s ago" % (M.fmt(c["rssi"], 0, "dBm"), M.fmt_age(c["seen_s"])))
               if live else "--", TEXT, PANEL, 2)
        # right: irrigation
        s.box(240, y, 234, 134, PANEL)
        s.text(248, y + 6, 218, "IRRIGATION", MUTED, PANEL, 1)
        lc = LEVEL_COLOR[irr["level"]] if live else GREY
        s.text(248, y + 18, 218, irr["status"] if live else "--", lc, PANEL, 2)
        s.text(248, y + 44, 218, "DOSE", MUTED, PANEL, 1)
        s.text(248, y + 56, 218, M.fmt(irr["dose_l"], 1, " L") if live else "--", TEXT, PANEL, 3)
        s.text(248, y + 84, 218, ("deficit %s   net %s" % (M.fmt(irr["deficit_mm"], 1), M.fmt(irr["net_mm"], 1)))
               if live else "", MUTED, PANEL, 1)
        s.text(248, y + 100, 218, "REASON", MUTED, PANEL, 1)
        s.text(248, y + 112, 218, irr["reason"] if live else "--", lc, PANEL, 2)
        # buttons
        y = 216
        if not live:
            self._button(6, y, 228, 54, "NO LINK", MUTED, PANEL2, self._act_irrigate)
        elif self.gate.armed(now):
            self._button(6, y, 228, 54, "TAP AGAIN", DARK, YELLOW, self._act_irrigate)
        else:
            self._button(6, y, 228, 54, "IRRIGATE NOW", DARK, GREEN, self._act_irrigate)
        self._button(240, y, 234, 54, "EMERGENCY STOP", TEXT, RED, self._act_stop)

    # ── AIR (Node B weather) ────────────────────────────────────────────────
    def _air(self, now):
        s, m = self.scr, self.model
        b, irr = m.node_b(now), m.irrigation(now)
        live = m.link_ok(now)
        cfg = m.config
        wf = b["weather_faults"]
        self._title("NODE B  WEATHER", (M.FAULT if wf else M.OK) if live and m.sensor else M.UNKNOWN,
                    ("SENSOR!" if wf else "ONLINE") if live and m.sensor else "NO DATA")
        tw = 152
        rain_lock = cfg["rain_lock_mm"] if cfg else None
        locked = irr["reason"] == "RAIN LOCK"
        tiles = (("AIR TEMP", M.fmt(b["air_temp"], 1), "C"), ("HUMIDITY", M.fmt(b["humidity"], 0), "%"),
                 ("PRESSURE", M.fmt(b["pressure"], 0), "hPa"), ("RAIN 24H", M.fmt(b["rain"], 1), "mm"),
                 ("VPD", M.fmt(irr["vpd"], 2), "kPa"), ("RAIN LOCK", "ON" if locked else "OFF", ""))
        for i, (lab, val, unit) in enumerate(tiles):
            col = (YELLOW if locked else GREEN) if lab == "RAIN LOCK" else TEXT
            self._tile(6 + (i % 3) * (tw + 6), 78 + (i // 3) * 56, tw, 52, lab, val, unit, col)
        y = 194
        s.box(6, y, 468, 64, PANEL)
        s.text(14, y + 6, 450, "RAINFALL AGAINST THE RAIN-LOCK LIMIT", MUTED, PANEL, 1)
        frac = (b["rain"] / rain_lock) if rain_lock and M.is_num(b["rain"]) else 0.0
        s.bar(14, y + 22, 452, 18, frac, YELLOW if frac >= 1.0 else BLUE, PANEL2)
        s.text(14, y + 46, 452, "%s of %s mm   (lock also needs soil at field capacity)" % (
            M.fmt(b["rain"], 1), M.fmt(rain_lock, 1)), MUTED, PANEL, 1)
        note = "faults: " + ", ".join(wf) if wf else ("humidity sensor not fitted: VPD unavailable"
                                                       if m.sensor and not M.is_num(b["humidity"]) else "")
        s.text(8, 266, 464, note, YELLOW if wf else MUTED, BG, 1)

    # ── SYS (Node B system) ─────────────────────────────────────────────────
    def _sys(self, now):
        s, m = self.scr, self.model
        b = m.node_b(now)
        live = m.link_ok(now)
        self._title("NODE B  SYSTEM", b["level"] if live else M.UNKNOWN, b["state"] if live else "NO LINK")
        s.box(6, 76, 228, 196, PANEL)
        if "fw" in b:
            rows = (("FIRMWARE", b["fw"], TEXT),
                    ("UPTIME", M.fmt_uptime(b["uptime_s"]), TEXT),
                    ("REBOOTS / LAST CAUSE", "%d  %s" % (b["reboots"], b["reboot_reason"]), TEXT),
                    ("FREE MEMORY (MIN)", "%dk (%dk) %s" % (b["heap_kb"], b["heap_min_kb"], b["heap_text"]),
                     {"OK": TEXT, "LOW": YELLOW}.get(b["heap_text"], RED)),
                    ("SD CARD USED", ("%d%% of %dMB" % (b["sd_pct"], b["sd_total_mb"])) if b["sd_ok"] else "NOT MOUNTED",
                     TEXT if b["sd_ok"] and b["sd_pct"] < 90 else YELLOW),
                    ("WIFI", M.fmt(b["wifi_rssi"], 0, " dBm") if b["wifi"] else "DISCONNECTED",
                     TEXT if b["wifi"] else YELLOW))
        else:
            rows = (("FIRMWARE", "--", MUTED),)
        for i in range(6):
            lab, val, col = rows[i] if i < len(rows) else ("", "", TEXT)
            self._row(14, 82 + i * 31, 212, lab, val, col)
        # right: buses and tasks
        s.box(240, 76, 234, 196, PANEL)
        s.text(248, 82, 218, "BUSES", MUTED, PANEL, 1)
        for i, (name, ok) in enumerate(b.get("buses", ())):
            col = GREEN if ok else RED
            x, y = 248 + (i % 3) * 74, 94 + (i // 3) * 30
            s.box(x, y, 70, 26, col)
            s.text(x + 2, y + 9, 66, name, DARK if ok else TEXT, col, 1, 1)
        s.text(248, 160, 218, "TASKS", MUTED, PANEL, 1)
        for i, (name, ok) in enumerate(b.get("tasks", ())):
            col = GREEN if ok else RED
            x, y = 248 + (i % 4) * 55, 172 + (i // 4) * 30
            s.box(x, y, 51, 26, col)
            s.text(x + 1, y + 9, 49, name, DARK if ok else TEXT, col, 1, 1)
        ok_frames = getattr(self, "link_stats", (0, 0))
        s.text(248, 240, 218, "LINK FRAMES ok %d  bad %d" % ok_frames, MUTED, PANEL, 1)
        s.text(248, 254, 218, "fault flag 0x%02X" % b.get("health_flag", 0) if "health_flag" in b else "",
               MUTED, PANEL, 1)

    # ── FARM (profile) ──────────────────────────────────────────────────────
    def _farm(self, now):
        s, m = self.scr, self.model
        c = m.config
        self._title("FARM PROFILE", M.OK if c else M.UNKNOWN, "LIVE" if c else "WAITING")
        s.box(6, 76, 468, 196, PANEL)
        if c:
            left = (("FARM / FIELD / ZONE", "%d / %d / %d" % (c["farm_id"], c["field_id"], c["default_zone_id"])),
                    ("FIELD AREA", M.fmt(c["field_area_m2"], 0, " m2")),
                    ("CROP", M.CROP_NAMES.get(c["crop_id"], "?")),
                    ("GROWTH STAGE", M.STAGE_NAMES.get(c["growth_stage"], "?")),
                    ("ROOT DEPTH", M.fmt(c["root_depth_m"], 2, " m")),
                    ("FIELD CAPACITY", M.fmt(c["field_capacity_vwc"], 1, " %")),
                    ("WILTING POINT", M.fmt(c["wilting_point_vwc"], 1, " %")))
            right = (("ALLOWED DEPLETION", M.fmt(c["mad_percent"], 0, " %")),
                     ("IRRIGATION EFFICIENCY", M.fmt(c["irrigation_efficiency"], 0, " %")),
                     ("MAX DOSE", M.fmt(c["max_dose_l"], 0, " L")),
                     ("MAX PER DAY", M.fmt(c["max_daily_l"], 0, " L")),
                     ("RAIN LOCK", M.fmt(c["rain_lock_mm"], 1, " mm")),
                     ("SETTLE AFTER WATERING", "%d min" % c["stab_delay_min"]))
        else:
            left = (("WAITING FOR NODE B", "--"),)
            right = ()
        for col, rows in ((0, left), (1, right)):
            for i in range(7 if col == 0 else 6):
                lab, val = rows[i] if i < len(rows) else ("", "")
                self._row(14 + col * 234, 80 + i * 27, 218, lab, val)
        self._button(252, 238, 214, 30, "RELOAD", TEXT, PANEL2, self._act_reload)
