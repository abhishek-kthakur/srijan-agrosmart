"""
hmi_sim.py - a stand-in for Node B, for evaluating the HMI on a bare Pico (hmi_demo.py).

It produces the same binary frames Node B sends (packed with pilink.py's own struct layouts, framed
with its checksum), so the demo exercises the real parser, model and screens - only the UART wire
is missing. It answers the three operator commands the way uart_task.cpp does:

    0xA1 IRRIGATE NOW    releases a latched stop and starts a manual irrigation
    0xA2 EMERGENCY STOP  stops the pump and latches the stop (shown as MANUAL STOP)
    0xA3 STATUS REQUEST  re-sends the farm profile

The scene cycles through situations the operator must be able to read; tapping DEMO on the screen
jumps to the next one. All values are simulated and the screen says DEMO the whole time.
Times are compressed: health every 2 s, sensor + decision every 3 s.
"""

import pilink as P

NAN = float("nan")

PHASES = (("ALL NORMAL", 30000), ("IRRIGATING", 30000), ("SETTLING", 15000), ("RAIN LOCK", 25000),
          ("NODE C LOST", 25000), ("FAULTS", 25000))

PROFILE = {
    "profile_version": 1, "reserved": 0, "farm_id": 1, "field_id": 1, "field_area_m2": 1200.0,
    "crop_id": 0, "growth_stage": 2, "root_depth_m": 0.4, "field_capacity_vwc": 32.0,
    "wilting_point_vwc": 14.0, "mad_percent": 50.0, "irrigation_efficiency": 82.0,
    "max_daily_l": 6000.0, "max_dose_l": 2000.0, "rain_lock_mm": 5.0, "stab_delay_min": 90,
    "default_zone_id": 1,
}

HEALTH_MS = 2000
DATA_MS = 3000
MANUAL_IRRIGATE_MS = 20000
MANUAL_STOP_MS = 45000
UPTIME_OFFSET_S = 3 * 3600  # pretend Node B has been up 3 h when the demo starts


def frame(ptype, payload):
    n = len(payload)
    return bytes((P.PKT_START, ptype, n & 0xFF, n >> 8)) + payload + bytes((P.crc8(payload), P.PKT_END))


class Simulator:
    def __init__(self, now_ms=0):
        self.t0 = now_ms
        self.phase = 0
        self.phase_at = now_ms
        self.vwc = 25.5
        self.rain = 0.0
        self.battery = 12.9
        self.seq = 0
        self.manual_stop_until = None
        self.manual_irrigate_until = None
        self.config_due = True
        self.next_health = now_ms
        self.next_data = now_ms + 500
        self.last_t = now_ms
        self.node_c_lost_at_s = None

    # ── scene control ───────────────────────────────────────────────────────
    def phase_name(self):
        return PHASES[self.phase][0]

    def next_phase(self, now_ms=None):
        self._enter((self.phase + 1) % len(PHASES), self.last_t if now_ms is None else now_ms)

    def _enter(self, phase, now_ms):
        self.phase = phase
        self.phase_at = now_ms
        name = PHASES[phase][0]
        if name == "ALL NORMAL":
            self.vwc, self.rain, self.battery = 25.5, 0.0, 12.9
        elif name == "IRRIGATING":
            self.vwc = 22.4
        elif name == "RAIN LOCK":
            self.vwc, self.rain = 30.5, 1.0
        elif name == "NODE C LOST":
            self.node_c_lost_at_s = self._uptime_s(now_ms) - 330  # last heard 5.5 min ago
        print("[DEMO] scene: " + name)

    def _uptime_s(self, now_ms):
        return UPTIME_OFFSET_S + (now_ms - self.t0) // 1000

    # ── operator commands (bytes the HMI writes) ────────────────────────────
    def command(self, byte, now_ms):
        if byte == P.CMD_IRRIGATE_NOW:
            self.manual_stop_until = None
            self.manual_irrigate_until = now_ms + MANUAL_IRRIGATE_MS
            print("[DEMO] Node B got IRRIGATE NOW")
        elif byte == P.CMD_EMERGENCY_STOP:
            self.manual_irrigate_until = None
            self.manual_stop_until = now_ms + MANUAL_STOP_MS
            print("[DEMO] Node B got EMERGENCY STOP")
        elif byte == P.CMD_STATUS_REQUEST:
            self.config_due = True
            print("[DEMO] Node B got STATUS REQUEST")

    # ── state ───────────────────────────────────────────────────────────────
    def _flags(self, now_ms):
        name = self.phase_name()
        stopped = self.manual_stop_until is not None and now_ms < self.manual_stop_until
        manual = self.manual_irrigate_until is not None and now_ms < self.manual_irrigate_until
        pumping = not stopped and (manual or (name == "IRRIGATING" and not stopped))
        return name, stopped, pumping

    def _evolve(self, now_ms):
        dt = (now_ms - self.last_t) / 1000.0
        self.last_t = now_ms
        name, stopped, pumping = self._flags(now_ms)
        if pumping:
            self.vwc += 0.25 * dt
            self.battery -= 0.002 * dt
        elif name == "RAIN LOCK":
            self.vwc += 0.12 * dt
            self.rain = min(9.0, self.rain + 0.4 * dt)
        else:
            self.vwc -= 0.04 * dt
        self.vwc = max(10.0, min(36.0, self.vwc))
        if name == "FAULTS":
            self.battery = 11.3

    def tick(self, now_ms):
        """Advance the scene to now_ms; returns the bytes Node B would have sent meanwhile."""
        if now_ms - self.phase_at >= PHASES[self.phase][1]:
            self._enter((self.phase + 1) % len(PHASES), now_ms)
        self._evolve(now_ms)
        out = b""
        if self.config_due:
            self.config_due = False
            out += frame(P.PKT_CONFIG, P.pack(P._CONFIG_FMT, P._CONFIG_FIELDS, PROFILE))
        if now_ms >= self.next_health:
            self.next_health = now_ms + HEALTH_MS
            out += frame(P.PKT_HEALTH, P.pack(P._HEALTH_FMT, P._HEALTH_FIELDS, self.health(now_ms)))
        if now_ms >= self.next_data:
            self.next_data = now_ms + DATA_MS
            self.seq += 1
            out += frame(P.PKT_SENSOR, P.pack(P._SENSOR_FMT, P._SENSOR_FIELDS, self.sensor(now_ms)))
            out += frame(P.PKT_DECISION, P.pack(P._DECISION_FMT, P._DECISION_FIELDS, self.decision(now_ms)))
        return out

    # ── frames ──────────────────────────────────────────────────────────────
    def health(self, now_ms):
        name, stopped, pumping = self._flags(now_ms)
        up = self._uptime_s(now_ms)
        faults = name == "FAULTS"
        c_lost = name == "NODE C LOST"
        h = {f: 0 for f in P._HEALTH_FIELDS}
        h.update(
            uptime_s=up, reboot_count=2, reboot_reason_last=0x00, firmware_version="1.0.0.0",
            heap_free_bytes=28000 if faults else 162000, heap_free_min_ever=24000 if faults else 141000,
            heap_severity=1 if faults else 0,
            i2c0_ok=1, i2c1_ok=1, hspi_sd_ok=0 if faults else 1, vspi_lora_ok=1, rain_gpio_ok=1,
            wifi_ok=0 if faults else 1, wifi_rssi=0 if faults else -61,
            node_a_last_seen_ms=(up - 2) * 1000, node_a_alive=1, node_a_rssi_last=-78,
            node_c_last_seen_ms=(self.node_c_lost_at_s if c_lost else up - 1) * 1000,
            node_c_alive=0 if c_lost else 1, node_c_rssi_last=-84,
            nodec_battery_v=self.battery, nodec_battery_ok=0 if faults else 1, nodec_seen=1,
            nodec_status_flag=0x03 if faults else (0x01 if pumping else (0x02 if name == "SETTLING" else 0x00)),
            task_alive_mask=0x7F & ~(1 << 4) if faults else 0x7F,
            sd_total_mb=30436, sd_used_mb=3650, sd_used_pct=12, sd_storage_critical=0,
            global_health_flag=0x80 if faults else 0x00,
        )
        for i in range(P.HTASK_COUNT):
            h["task_stack_min_%d" % i] = 1200
        h["bus_status_mask"] = 0xFF
        return h

    def sensor(self, now_ms):
        name = self.phase_name()
        t = (now_ms - self.t0) / 1000.0
        return {
            "record_id": "SIM_%06d" % self.seq, "timestamp_epoch": 0, "boot_time_ms": now_ms & 0xFFFFFFFF,
            "record_sequence": self.seq, "timestamp_valid": 0,
            "vwc_percent": self.vwc, "soil_temp": 24.6, "ec": 850.0, "ph": 6.6,
            "nitrogen": 42.0, "phosphorus": 18.0, "potassium": 160.0,
            "gps_valid": 1, "latitude": 12.97160, "longitude": 77.59460,
            "air_temp": 27.5 + 2.5 * ((t % 60) / 60.0), "humidity": NAN, "pressure": 1008.4,
            "rainfall": self.rain,
            "health_flag": (0x01 | 0x80) if name == "FAULTS" else 0x00,
        }

    def decision(self, now_ms):
        name, stopped, pumping = self._flags(now_ms)
        p = PROFILE
        fc, wp = p["field_capacity_vwc"], p["wilting_point_vwc"]
        trigger = fc - (fc - wp) * p["mad_percent"] / 100.0
        taw = (fc - wp) / 100.0 * p["root_depth_m"] * 1000.0
        deficit = max(0.0, (fc - self.vwc) / 100.0 * p["root_depth_m"] * 1000.0)
        dose = min(deficit * p["field_area_m2"] / (p["irrigation_efficiency"] / 100.0), p["max_dose_l"])
        required, status, reason = 0, 0x00, 0x19
        if stopped:
            status, reason = 0x04, 0x15
        elif pumping:
            required, status, reason = 1, 0x02, 0x1B
        elif name == "SETTLING":
            status, reason = 0x03, 0x18
        elif name == "NODE C LOST":
            status, reason = 0x04, 0x13
        elif name == "FAULTS":
            status, reason = 0x04, 0x12
        elif self.rain >= p["rain_lock_mm"] and self.vwc >= fc:
            reason = 0x10
        elif self.vwc < trigger:
            required, status, reason = 1, 0x01, 0x01
        return {
            "decision_id": "DEC_%06d" % self.seq, "record_id": "SIM_%06d" % self.seq,
            "timestamp_epoch": 0, "boot_time_ms": now_ms & 0xFFFFFFFF, "record_sequence": self.seq,
            "timestamp_valid": 0, "taw_mm": taw, "raw_mm": taw * p["mad_percent"] / 100.0,
            "deficit_mm": deficit, "net_required_mm": deficit if required else 0.0,
            "gross_required_l": dose if required else 0.0, "vpd_kpa": NAN,
            "irrigation_required": required, "status_flag": status, "decision_reason": reason,
        }


class SimUart:
    """Looks like machine.UART to PiLink; behind it is the simulator."""

    def __init__(self, sim, clock):
        self.sim = sim
        self.clock = clock
        self.buf = b""

    def any(self):
        self.buf += self.sim.tick(self.clock())
        return len(self.buf)

    def read(self, n):
        out, self.buf = self.buf[:n], self.buf[n:]
        return out

    def write(self, data):
        for b in data:
            self.sim.command(b, self.clock())
        return len(data)
