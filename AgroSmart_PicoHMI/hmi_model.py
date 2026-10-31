"""
hmi_model.py - everything the HMI shows, derived from Node B's UART frames.

Pure Python: no machine, display or UART imports, so every rule runs and is tested on a PC
(tests/test_hmi_model.py). The UI only reads what this module computes.

Sources (all from Node B, see pilink.py):
    PKT_HEALTH   SystemHealthState   Node B itself + Node A/C liveness, RSSI, Node C battery
    PKT_SENSOR   MasterSensorRecord  Node A soil/GPS + Node B weather
    PKT_DECISION IrrigationDecision  water balance and the irrigation decision
    PKT_CONFIG   FarmProfile         the active farm profile (static)

Nothing is invented: a value that has not arrived (or is NaN) is shown as "--".
"""

# ── Codes from libraries/AgroSmart_Common/src/enums.h (tests/test_uart_contract.py keeps the
#    reason table in step with the firmware) ────────────────────────────────────────────────
REASON_RAIN_LOCK = 0x10
REASON_MANUAL_OVERRIDE = 0x15

DECISION_REASON_TEXT = {
    0x00: "NONE", 0x01: "DEFICIT", 0x10: "RAIN LOCK", 0x11: "LOW BATTERY",
    0x12: "SENSOR FAULT", 0x13: "LORA FAULT", 0x14: "SD FAULT",
    0x15: "MANUAL STOP", 0x16: "CONFIG FAULT", 0x17: "DAILY LIMIT",
    0x18: "SETTLING", 0x19: "SOIL OK", 0x1A: "INTERNAL FAULT",
    0x1B: "IN PROGRESS", 0x1C: "COOLDOWN", 0x1D: "ACTUATOR FAULT",
}

IRRIGATION_STATUS_TEXT = {
    0x00: "NOT NEEDED", 0x01: "REQUIRED", 0x02: "IN PROGRESS", 0x03: "COMPLETED",
    0x04: "BLOCKED", 0x05: "ABORTED", 0x06: "FAILED", 0x07: "TIME LIMIT",
}
IRRIGATION_IN_PROGRESS = 0x02

NODEC_STATUS_TEXT = {
    0x00: "READY", 0x01: "PUMP RUNNING", 0x02: "PUMP STOPPED", 0x03: "LOW BATTERY",
    0x04: "FLOW FAULT", 0x05: "NO RESPONSE", 0x06: "HW FAULT",
}
NODEC_PUMP_RUNNING = 0x01
NODEC_FAULTS = (0x04, 0x05, 0x06)

CROP_NAMES = {0: "VEGETABLE", 1: "GRAIN", 2: "FRUIT", 3: "FIBER", 4: "OTHER"}
STAGE_NAMES = {0: "INITIAL", 1: "DEVELOPMENT", 2: "MID-SEASON", 3: "LATE SEASON", 4: "HARVEST"}
REBOOT_REASON_TEXT = {0x00: "POWER ON", 0x01: "LOW HEAP", 0x02: "WATCHDOG", 0x03: "MANUAL", 0xFF: "UNKNOWN"}
HEAP_SEVERITY_TEXT = {0: "OK", 1: "LOW", 2: "CRITICAL"}

# health_flag (MasterSensorRecord) and global_health_flag (SystemHealthState) share these bits
FLAG_SOIL = 0x01
FLAG_GPS = 0x02
FLAG_NODEA_COMM = 0x04
FLAG_BMP280 = 0x10
FLAG_RAIN = 0x20
FLAG_RTC = 0x40
FLAG_SD = 0x80
FLAG_TEXT = {
    FLAG_SOIL: "SOIL SENSOR", FLAG_GPS: "GPS FIX", FLAG_NODEA_COMM: "NODE A LINK",
    FLAG_BMP280: "BMP280", FLAG_RAIN: "RAIN GAUGE", FLAG_RTC: "RTC", FLAG_SD: "SD CARD",
}

TASK_NAMES = ("LORA", "UART", "DECIDE", "SD", "CLOUD", "ENV", "LED")  # health_task.h HealthTaskId order

# Status levels (also the alarm severities). UNKNOWN = no data yet.
OK, WARN, FAULT, UNKNOWN = 0, 1, 2, 3

# Node B sends PKT_HEALTH every 60 s in production (10 s in DEVELOPMENT_MODE). Two and a half
# intervals of silence means the link is down, not just a slow frame.
LINK_TIMEOUT_MS = 150000


def is_num(v):
    return v is not None and v == v  # NaN != NaN


def fmt(v, decimals=1, unit=""):
    """Number with fixed decimals and unit, or '--' if missing / NaN."""
    if not is_num(v):
        return "--"
    return ("%." + str(decimals) + "f%s") % (v, unit)


def fmt_age(seconds):
    """12s, 5m, 3h, 2d - or '--' if never."""
    if seconds is None:
        return "--"
    s = int(seconds)
    if s < 60:
        return "%ds" % s
    if s < 3600:
        return "%dm" % (s // 60)
    if s < 86400:
        return "%dh" % (s // 3600)
    return "%dd" % (s // 86400)


def fmt_uptime(seconds):
    s = int(seconds)
    d, s = divmod(s, 86400)
    h, s = divmod(s, 3600)
    m = s // 60
    return "%dd %02dh %02dm" % (d, h, m) if d else "%02dh %02dm" % (h, m)


def flag_names(flags, bits):
    return [FLAG_TEXT[b] for b in bits if flags & b]


class Model:
    """Latest frame of each type plus the local time it arrived (ms, from the caller's clock)."""

    def __init__(self, link_timeout_ms=LINK_TIMEOUT_MS):
        self.link_timeout_ms = link_timeout_ms
        self.health = self.sensor = self.decision = self.config = None
        self.t_health = self.t_sensor = self.t_decision = self.t_config = None

    def update(self, kind, data, now_ms):
        """kind: 'health' | 'sensor' | 'decision' | 'config'; data: the parsed dict from pilink."""
        if kind == "health":
            self.health, self.t_health = data, now_ms
        elif kind == "sensor":
            self.sensor, self.t_sensor = data, now_ms
        elif kind == "decision":
            self.decision, self.t_decision = data, now_ms
        elif kind == "config":
            self.config, self.t_config = data, now_ms

    # ── helpers ──────────────────────────────────────────────────────────────
    @staticmethod
    def _age_s(t, now_ms):
        return None if t is None else max(0, (now_ms - t) // 1000)

    def link(self, now_ms):
        """(level, text) of the Node B link itself."""
        if self.health is None:
            return UNKNOWN, "NO LINK"
        if now_ms - self.t_health > self.link_timeout_ms:
            return FAULT, "LINK LOST"
        return OK, "LINK OK"

    def link_ok(self, now_ms):
        return self.link(now_ms)[0] == OK

    def _seen_age_s(self, last_seen_ms, now_ms):
        """Seconds since Node B last heard a node: Node B's own clock at the health frame plus the
        time since that frame arrived here."""
        h = self.health
        if h is None or not last_seen_ms:
            return None
        at_frame = max(0, h["uptime_s"] * 1000 - last_seen_ms) // 1000
        return at_frame + self._age_s(self.t_health, now_ms)

    # ── Node A: field sensor ─────────────────────────────────────────────────
    def node_a(self, now_ms):
        h, s, c = self.health, self.sensor, self.config
        flags = s["health_flag"] if s else 0
        out = {
            "seen_s": self._seen_age_s(h["node_a_last_seen_ms"], now_ms) if h else None,
            "rssi": h["node_a_rssi_last"] if h and h["node_a_last_seen_ms"] else None,
            "vwc": s["vwc_percent"] if s else None,
            "soil_temp": s["soil_temp"] if s else None,
            "ec": s["ec"] if s else None,
            "ph": s["ph"] if s else None,
            "n": s["nitrogen"] if s else None,
            "p": s["phosphorus"] if s else None,
            "k": s["potassium"] if s else None,
            "gps": bool(s["gps_valid"]) if s else False,
            "lat": s["latitude"] if s else None,
            "lon": s["longitude"] if s else None,
            "faults": flag_names(flags, (FLAG_SOIL, FLAG_NODEA_COMM)),
            "data_s": self._age_s(self.t_sensor, now_ms),
        }
        if c:
            fc, wp = c["field_capacity_vwc"], c["wilting_point_vwc"]
            out["fc"], out["wp"] = fc, wp
            out["trigger"] = fc - (fc - wp) * c["mad_percent"] / 100.0  # irrigate below this VWC
        else:
            out["fc"] = out["wp"] = out["trigger"] = None
        if h is None:
            out["level"], out["state"] = UNKNOWN, "NO DATA"
        elif not h["node_a_last_seen_ms"]:
            out["level"], out["state"] = UNKNOWN, "NOT SEEN"
        elif not h["node_a_alive"]:
            out["level"], out["state"] = FAULT, "LOST"
        elif flags & FLAG_SOIL:
            out["level"], out["state"] = FAULT, "SENSOR FAULT"
        elif flags & FLAG_NODEA_COMM:
            out["level"], out["state"] = WARN, "LINK ERRORS"
        else:
            out["level"], out["state"] = OK, "ONLINE"
        out["moisture_level"] = self._moisture_level(out)
        return out

    @staticmethod
    def _moisture_level(a):
        v, wp, trig = a["vwc"], a["wp"], a["trigger"]
        if not is_num(v) or wp is None:
            return UNKNOWN
        if v <= wp:
            return FAULT
        if v <= trig:
            return WARN
        return OK

    # ── Node C: pump controller ──────────────────────────────────────────────
    def node_c(self, now_ms):
        h = self.health
        out = {
            "seen_s": self._seen_age_s(h["node_c_last_seen_ms"], now_ms) if h else None,
            "rssi": h["node_c_rssi_last"] if h and h["nodec_seen"] else None,
            "battery_v": h["nodec_battery_v"] if h and h["nodec_seen"] else None,
            "battery_ok": bool(h["nodec_battery_ok"]) if h else None,
            "status": h["nodec_status_flag"] if h and h["nodec_seen"] else None,
            "pumping": False,
        }
        out["status_text"] = NODEC_STATUS_TEXT.get(out["status"], "--") if out["status"] is not None else "--"
        if h is None:
            out["level"], out["state"] = UNKNOWN, "NO DATA"
        elif not h["nodec_seen"]:
            out["level"], out["state"] = UNKNOWN, "NOT SEEN"
        elif not h["node_c_alive"]:
            out["level"], out["state"] = FAULT, "LOST"
        elif h["nodec_status_flag"] in NODEC_FAULTS:
            out["level"], out["state"] = FAULT, out["status_text"]
        elif not h["nodec_battery_ok"] or h["nodec_status_flag"] == 0x03:
            out["level"], out["state"] = WARN, "LOW BATTERY"
        elif h["nodec_status_flag"] == NODEC_PUMP_RUNNING:
            out["level"], out["state"] = OK, "PUMPING"
            out["pumping"] = True
        else:
            out["level"], out["state"] = OK, "READY"
        return out

    # ── Node B: gateway ──────────────────────────────────────────────────────
    def node_b(self, now_ms):
        h, s = self.health, self.sensor
        out = {
            "air_temp": s["air_temp"] if s else None,
            "humidity": s["humidity"] if s else None,
            "pressure": s["pressure"] if s else None,
            "rain": s["rainfall"] if s else None,
            "weather_faults": flag_names(s["health_flag"], (FLAG_BMP280, FLAG_RAIN, FLAG_RTC, FLAG_SD)) if s else [],
        }
        if h is None:
            out.update(level=UNKNOWN, state="NO DATA", faults=[], warnings=[])
            return out
        faults = flag_names(h["global_health_flag"], (FLAG_BMP280, FLAG_RTC, FLAG_SD))
        warnings = []
        if h["heap_severity"] == 2:
            faults.append("MEMORY CRITICAL")
        elif h["heap_severity"] == 1:
            warnings.append("MEMORY LOW")
        stale = [TASK_NAMES[i] for i in range(len(TASK_NAMES)) if not h["task_alive_mask"] & (1 << i)]
        if stale:
            warnings.append("TASK STALLED: " + " ".join(stale))
        if not h["wifi_ok"]:
            warnings.append("NO WIFI")
        if h["sd_storage_critical"]:
            warnings.append("SD NEARLY FULL")
        out.update(
            faults=faults, warnings=warnings, stale_tasks=stale,
            fw=h["firmware_version"], uptime_s=h["uptime_s"], reboots=h["reboot_count"],
            reboot_reason=REBOOT_REASON_TEXT.get(h["reboot_reason_last"], "0x%02X" % h["reboot_reason_last"]),
            heap_kb=h["heap_free_bytes"] // 1024, heap_min_kb=h["heap_free_min_ever"] // 1024,
            heap_text=HEAP_SEVERITY_TEXT.get(h["heap_severity"], "?"),
            sd_pct=h["sd_used_pct"], sd_total_mb=h["sd_total_mb"], sd_ok=bool(h["hspi_sd_ok"]),
            wifi=bool(h["wifi_ok"]), wifi_rssi=h["wifi_rssi"] if h["wifi_ok"] else None,
            buses=(("I2C-0", h["i2c0_ok"]), ("I2C-1", h["i2c1_ok"]), ("SD", h["hspi_sd_ok"]),
                   ("LORA", h["vspi_lora_ok"]), ("RAIN", h["rain_gpio_ok"]), ("WIFI", h["wifi_ok"])),
            tasks=tuple((TASK_NAMES[i], bool(h["task_alive_mask"] & (1 << i))) for i in range(len(TASK_NAMES))),
            health_flag=h["global_health_flag"],
        )
        if faults:
            out["level"], out["state"] = FAULT, "FAULT"
        elif warnings:
            out["level"], out["state"] = WARN, "WARNING"
        else:
            out["level"], out["state"] = OK, "HEALTHY"
        return out

    # ── Irrigation decision ──────────────────────────────────────────────────
    def irrigation(self, now_ms):
        d = self.decision
        if d is None:
            return {"level": UNKNOWN, "headline": "WAITING FOR DATA", "reason": "--", "status": "--",
                    "dose_l": None, "deficit_mm": None, "net_mm": None, "taw_mm": None, "raw_mm": None,
                    "vpd": None, "required": False, "running": False, "data_s": None}
        required = bool(d["irrigation_required"])
        running = d["status_flag"] == IRRIGATION_IN_PROGRESS
        reason = DECISION_REASON_TEXT.get(d["decision_reason"], "0x%02X" % d["decision_reason"])
        code = d["decision_reason"]
        if running or code == 0x1B:
            level, headline = OK, "IRRIGATING"
        elif required:
            level, headline = WARN, "IRRIGATE"
        elif code in (0x00, 0x19):
            level, headline = OK, "NO WATER NEEDED"
        elif code == REASON_RAIN_LOCK:
            level, headline = OK, "RAIN LOCK"
        elif code == 0x18:
            level, headline = OK, "SETTLING"
        else:
            level, headline = WARN, "HELD: " + reason
        return {"level": level, "headline": headline, "reason": reason,
                "status": IRRIGATION_STATUS_TEXT.get(d["status_flag"], "0x%02X" % d["status_flag"]),
                "dose_l": d["gross_required_l"], "deficit_mm": d["deficit_mm"], "net_mm": d["net_required_mm"],
                "taw_mm": d["taw_mm"], "raw_mm": d["raw_mm"], "vpd": d["vpd_kpa"],
                "required": required, "running": running, "data_s": self._age_s(self.t_decision, now_ms),
                "manual_stop": d["decision_reason"] == REASON_MANUAL_OVERRIDE}

    # ── Alarm list: every active problem, most severe first ─────────────────
    def alarms(self, now_ms):
        out = []
        lvl, text = self.link(now_ms)
        if lvl != OK:
            out.append((FAULT if lvl == FAULT else WARN, "NODE B " + text))
            return out  # everything else would be stale
        a, b, c, irr = self.node_a(now_ms), self.node_b(now_ms), self.node_c(now_ms), self.irrigation(now_ms)
        if a["level"] in (FAULT, WARN):
            out.append((a["level"], "NODE A " + a["state"]))
        elif a["level"] == UNKNOWN:
            out.append((WARN, "NODE A " + a["state"]))
        if c["level"] in (FAULT, WARN):
            out.append((c["level"], "NODE C " + c["state"]))
        elif c["level"] == UNKNOWN:
            out.append((WARN, "NODE C " + c["state"]))
        for f in b.get("faults", []):
            out.append((FAULT, "NODE B " + f))
        for w in b.get("warnings", []):
            out.append((WARN, "NODE B " + w))
        if a["moisture_level"] == FAULT:
            out.append((FAULT, "SOIL BELOW WILTING POINT"))
        if irr.get("manual_stop"):
            out.append((WARN, "EMERGENCY STOP LATCHED"))
        elif irr["level"] == WARN and not irr["required"]:
            out.append((WARN, "IRRIGATION " + irr["headline"]))
        out.sort(key=lambda e: -e[0])
        return out
