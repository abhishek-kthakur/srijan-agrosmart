"""Host tests for the Pico HMI: data model, simulated Node B, frame parser and screens.

    python -I AgroSmart_PicoHMI/tests/test_hmi.py
"""
import os
import random
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fakes  # noqa: E402

fakes.install_micropython_stubs()
import hmi_model as M  # noqa: E402
import hmi_sim  # noqa: E402
import hmi_ui  # noqa: E402
import pilink  # noqa: E402

NAN = float("nan")


def health(**over):
    h = {f: 0 for f in pilink._HEALTH_FIELDS}
    h.update(uptime_s=1000, firmware_version="1.0.0.0", heap_free_bytes=160000, heap_free_min_ever=140000,
             i2c0_ok=1, i2c1_ok=1, hspi_sd_ok=1, vspi_lora_ok=1, rain_gpio_ok=1, wifi_ok=1, wifi_rssi=-60,
             node_a_last_seen_ms=990000, node_a_alive=1, node_a_rssi_last=-80,
             node_c_last_seen_ms=995000, node_c_alive=1, node_c_rssi_last=-85,
             nodec_battery_v=12.8, nodec_battery_ok=1, nodec_seen=1, nodec_status_flag=0,
             task_alive_mask=0x7F, sd_total_mb=30000, sd_used_pct=10)
    h.update(over)
    return h


def sensor(**over):
    s = {"vwc_percent": 26.0, "soil_temp": 24.0, "ec": 800.0, "ph": 6.5, "nitrogen": 40.0, "phosphorus": 20.0,
         "potassium": 150.0, "gps_valid": 1, "latitude": 12.0, "longitude": 77.0, "air_temp": 28.0,
         "humidity": NAN, "pressure": 1008.0, "rainfall": 0.0, "health_flag": 0}
    s.update(over)
    return s


def decision(**over):
    d = {"taw_mm": 72.0, "raw_mm": 36.0, "deficit_mm": 24.0, "net_required_mm": 0.0, "gross_required_l": 0.0,
         "vpd_kpa": NAN, "irrigation_required": 0, "status_flag": 0, "decision_reason": 0x19}
    d.update(over)
    return d


def model_with(h=None, s=None, d=None, c=None, t=0):
    m = M.Model()
    for kind, data in (("health", h), ("sensor", s), ("decision", d), ("config", c)):
        if data is not None:
            m.update(kind, data, t)
    return m


class ModelTest(unittest.TestCase):
    def test_nothing_received_means_no_link_and_unknown_nodes(self):
        m = M.Model()
        self.assertEqual(m.link(0), (M.UNKNOWN, "NO LINK"))
        self.assertEqual(m.node_a(0)["level"], M.UNKNOWN)
        self.assertEqual(m.node_c(0)["level"], M.UNKNOWN)
        self.assertEqual(m.alarms(0), [(M.WARN, "NODE B NO LINK")])

    def test_link_lost_after_the_timeout(self):
        m = model_with(h=health())
        self.assertEqual(m.link(M.LINK_TIMEOUT_MS), (M.OK, "LINK OK"))
        self.assertEqual(m.link(M.LINK_TIMEOUT_MS + 1), (M.FAULT, "LINK LOST"))
        self.assertEqual(m.alarms(M.LINK_TIMEOUT_MS + 1), [(M.FAULT, "NODE B LINK LOST")])

    def test_seen_age_combines_node_b_clock_and_frame_age(self):
        m = model_with(h=health())  # uptime 1000 s, Node A heard at 990 s
        self.assertEqual(m.node_a(0)["seen_s"], 10)
        self.assertEqual(m.node_a(5000)["seen_s"], 15)  # 5 s after the frame arrived

    def test_node_a_states(self):
        self.assertEqual(model_with(h=health(), s=sensor()).node_a(0)["state"], "ONLINE")
        self.assertEqual(model_with(h=health(node_a_alive=0)).node_a(0)["state"], "LOST")
        self.assertEqual(model_with(h=health(node_a_last_seen_ms=0)).node_a(0)["state"], "NOT SEEN")
        a = model_with(h=health(), s=sensor(health_flag=0x01)).node_a(0)
        self.assertEqual((a["level"], a["state"]), (M.FAULT, "SENSOR FAULT"))

    def test_moisture_level_against_the_profile(self):
        c = dict(hmi_sim.PROFILE)  # FC 32, WP 14, MAD 50 -> irrigate below 23
        for vwc, level in ((30.0, M.OK), (22.0, M.WARN), (13.0, M.FAULT), (NAN, M.UNKNOWN)):
            a = model_with(h=health(), s=sensor(vwc_percent=vwc), c=c).node_a(0)
            self.assertEqual(a["moisture_level"], level, vwc)
        self.assertAlmostEqual(model_with(c=c).node_a(0)["trigger"], 23.0)

    def test_node_c_states(self):
        self.assertEqual(model_with(h=health()).node_c(0)["state"], "READY")
        self.assertEqual(model_with(h=health(nodec_status_flag=1)).node_c(0)["state"], "PUMPING")
        self.assertEqual(model_with(h=health(nodec_battery_ok=0)).node_c(0)["state"], "LOW BATTERY")
        self.assertEqual(model_with(h=health(nodec_status_flag=6)).node_c(0)["level"], M.FAULT)
        self.assertEqual(model_with(h=health(node_c_alive=0)).node_c(0)["state"], "LOST")
        self.assertEqual(model_with(h=health(nodec_seen=0)).node_c(0)["state"], "NOT SEEN")

    def test_node_b_faults_and_warnings(self):
        self.assertEqual(model_with(h=health()).node_b(0)["state"], "HEALTHY")
        b = model_with(h=health(global_health_flag=0x80, hspi_sd_ok=0)).node_b(0)
        self.assertEqual((b["level"], b["faults"]), (M.FAULT, ["SD CARD"]))
        b = model_with(h=health(wifi_ok=0, heap_severity=1, task_alive_mask=0x7F & ~(1 << 4))).node_b(0)
        self.assertEqual(b["level"], M.WARN)
        self.assertIn("NO WIFI", b["warnings"])
        self.assertIn("MEMORY LOW", b["warnings"])
        self.assertIn("TASK STALLED: CLOUD", b["warnings"])

    def test_irrigation_headlines(self):
        cases = ((dict(), "NO WATER NEEDED"), (dict(decision_reason=0x10), "RAIN LOCK"),
                 (dict(irrigation_required=1, status_flag=1, decision_reason=0x01), "IRRIGATE"),
                 (dict(irrigation_required=1, status_flag=2, decision_reason=0x1B), "IRRIGATING"),
                 (dict(status_flag=4, decision_reason=0x12), "HELD: SENSOR FAULT"),
                 (dict(status_flag=3, decision_reason=0x18), "SETTLING"))
        for over, headline in cases:
            self.assertEqual(model_with(h=health(), d=decision(**over)).irrigation(0)["headline"], headline)
        irr = model_with(h=health(), d=decision(status_flag=4, decision_reason=0x15)).irrigation(0)
        self.assertTrue(irr["manual_stop"])

    def test_alarms_most_severe_first(self):
        m = model_with(h=health(node_c_alive=0, wifi_ok=0), s=sensor(), d=decision())
        al = m.alarms(0)
        self.assertEqual(al[0], (M.FAULT, "NODE C LOST"))
        self.assertIn((M.WARN, "NODE B NO WIFI"), al)

    def test_formatting(self):
        self.assertEqual(M.fmt(NAN), "--")
        self.assertEqual(M.fmt(None), "--")
        self.assertEqual(M.fmt(1.234, 2, " V"), "1.23 V")
        self.assertEqual([M.fmt_age(s) for s in (None, 5, 120, 7200, 172800)], ["--", "5s", "2m", "2h", "2d"])
        self.assertEqual(M.fmt_uptime(3 * 3600 + 5 * 60), "03h 05m")


def run_sim(start_phase=0, ms=12000, commands=()):
    clock = fakes.Clock(0)
    sim = hmi_sim.Simulator(0)
    if start_phase:
        sim._enter(start_phase, 0)
    link = pilink.PiLink(uart=hmi_sim.SimUart(sim, clock))
    model = M.Model()
    for _ in range(0, ms, 250):
        clock.advance(250)
        for at, cmd in commands:
            if at == clock():
                link.send_command(cmd)
        for ev in link.poll():
            model.update(ev, getattr(link, "last_" + ev), clock())
    return model, sim, link, clock


class SimulatorTest(unittest.TestCase):
    def test_every_frame_parses_cleanly(self):
        model, sim, link, clock = run_sim(ms=60000)
        self.assertEqual(link.packets_bad, 0)
        self.assertGreater(link.packets_ok, 40)
        for part in ("health", "sensor", "decision", "config"):
            self.assertIsNotNone(getattr(model, part), part)

    def test_each_scene_drives_the_expected_screen_state(self):
        def scene(i, ms=12000):
            m, _, _, c = run_sim(i, ms)
            return m, c()

        m, t = scene(0)
        self.assertEqual(m.irrigation(t)["headline"], "NO WATER NEEDED")
        self.assertEqual(m.alarms(t), [])
        m, t = scene(1)
        self.assertEqual(m.irrigation(t)["headline"], "IRRIGATING")
        self.assertEqual(m.node_c(t)["state"], "PUMPING")
        m, t = scene(2)
        self.assertEqual(m.irrigation(t)["headline"], "SETTLING")
        m, t = scene(3, 20000)
        self.assertEqual(m.irrigation(t)["headline"], "RAIN LOCK")
        m, t = scene(4)
        self.assertEqual(m.node_c(t)["state"], "LOST")
        m, t = scene(5)
        self.assertEqual(m.node_b(t)["level"], M.FAULT)
        self.assertEqual(m.node_a(t)["state"], "SENSOR FAULT")
        self.assertEqual(m.node_c(t)["state"], "LOW BATTERY")

    def test_commands_reach_the_simulated_node_b(self):
        m, _, _, c = run_sim(0, 12000, ((2000, pilink.CMD_EMERGENCY_STOP),))
        self.assertTrue(m.irrigation(c())["manual_stop"])
        self.assertIn((M.WARN, "EMERGENCY STOP LATCHED"), m.alarms(c()))
        m, _, _, c = run_sim(0, 12000, ((2000, pilink.CMD_EMERGENCY_STOP), (5000, pilink.CMD_IRRIGATE_NOW)))
        self.assertEqual(m.irrigation(c())["headline"], "IRRIGATING")  # irrigate releases the stop
        _, _, link, _ = run_sim(0, 3000)
        before = link.packets_ok
        sim_cfg = run_sim(0, 9000, ((6000, pilink.CMD_STATUS_REQUEST),))[2]
        self.assertGreater(sim_cfg.packets_ok, before)

    def test_parser_survives_line_noise(self):
        rnd = random.Random(7)
        sim = hmi_sim.Simulator(0)
        good = b"".join(sim.tick(t) for t in range(0, 30000, 500))
        noisy = bytearray()
        for i in range(0, len(good), 37):
            noisy += good[i:i + 37]
            noisy += bytes(rnd.randrange(256) for _ in range(rnd.randrange(4)))
        noisy += b"\x7e\x01\xff\xff"  # a fake header announcing a 65535-byte frame
        noisy += good
        link = pilink.PiLink(uart=hmi_sim.SimUart(hmi_sim.Simulator(0), lambda: 0))
        link.feed(bytes(noisy))
        self.assertIsNotNone(link.last_health)  # still decoding after the noise
        self.assertGreaterEqual(link.packets_bad, 1)


class Sent:
    def __init__(self):
        self.cmds = []

    def actions(self):
        return {"irrigate": lambda: self.cmds.append("irrigate"), "stop": lambda: self.cmds.append("stop"),
                "status": lambda: self.cmds.append("status")}


def ui_for(model, demo=None):
    lcd = fakes.RecordingLCD()
    sent = Sent()
    ui = hmi_ui.HMI(lcd, model, sent.actions(), lambda a, b: a - b, demo)
    return ui, lcd, sent


def centre(btn):
    x, y, w, h, _ = btn
    return x + w // 2, y + h // 2


class ScreenTest(unittest.TestCase):
    def test_every_page_in_every_scene_stays_on_screen(self):
        for si in range(len(hmi_sim.PHASES)):
            model, sim, _, clock = run_sim(si, 12000)
            for page in range(len(hmi_ui.TABS)):
                ui, lcd, _ = ui_for(model, sim)
                ui.page = page
                ui.render(clock())
                self.assertEqual(lcd.errors, [], (si, page))
                for b in ui.buttons:
                    x, y, w, h, _ = b
                    self.assertTrue(0 <= x and 0 <= y and x + w <= 480 and y + h <= 320, (si, page, b))
                    self.assertGreaterEqual(h, 26, "button too small to touch reliably")

    def test_page_buttons_do_not_overlap(self):
        model, sim, _, clock = run_sim(0, 12000)
        for page in range(len(hmi_ui.TABS)):
            ui, _, _ = ui_for(model, sim)
            ui.page = page
            ui.render(clock())
            bs = ui.buttons
            for i in range(len(bs)):
                for j in range(i + 1, len(bs)):
                    a, b = bs[i], bs[j]
                    overlap = a[0] < b[0] + b[2] and b[0] < a[0] + a[2] and a[1] < b[1] + b[3] and b[1] < a[1] + a[3]
                    self.assertFalse(overlap, (page, a[:4], b[:4]))

    def test_unchanged_screen_redraws_nothing(self):
        model, sim, _, clock = run_sim(0, 12000)
        ui, lcd, _ = ui_for(model, sim)
        ui.render(clock())
        n = len(lcd.calls)
        ui.render(clock())
        self.assertEqual(len(lcd.calls), n)

    def test_nav_tabs_switch_pages(self):
        model, sim, _, clock = run_sim(0, 12000)
        ui, lcd, _ = ui_for(model, sim)
        ui.render(clock())
        for page in range(len(hmi_ui.TABS)):
            ui.touch(page * 80 + 40, 300, clock())
            self.assertEqual(ui.page, page)
        self.assertIn("FARM PROFILE", lcd.all_text())

    def test_stop_works_from_every_page_with_one_tap(self):
        model, sim, _, clock = run_sim(0, 12000)
        ui, _, sent = ui_for(model, sim)
        for page in range(len(hmi_ui.TABS)):
            ui.show_page(page, clock())
            ui.touch(430, 20, clock())
        self.assertEqual(sent.cmds, ["stop"] * len(hmi_ui.TABS))

    def test_irrigate_needs_two_taps_within_the_window(self):
        model, sim, _, clock = run_sim(0, 12000)
        ui, lcd, sent = ui_for(model, sim)
        ui.show_page(hmi_ui.PAGE_PUMP, clock())
        btn = (6, 216, 228, 54, None)
        ui.touch(*centre(btn), clock())
        self.assertEqual(sent.cmds, [])
        self.assertIn("TAP AGAIN", lcd.all_text())
        ui.touch(*centre(btn), clock() + 1000)
        self.assertEqual(sent.cmds, ["irrigate"])
        ui.touch(*centre(btn), clock() + 2000)  # arms again, does not send
        ui.touch(*centre(btn), clock() + 2000 + hmi_ui.IRRIGATE_CONFIRM_MS + 1)  # too late: re-arms
        self.assertEqual(sent.cmds, ["irrigate"])

    def test_irrigate_refused_without_a_link(self):
        ui, lcd, sent = ui_for(M.Model())
        ui.show_page(hmi_ui.PAGE_PUMP, 0)
        ui.touch(100, 240, 0)
        ui.touch(100, 240, 100)
        self.assertEqual(sent.cmds, [])
        self.assertIn("NO LINK", lcd.all_text())

    def test_reload_requests_the_profile(self):
        model, sim, _, clock = run_sim(0, 12000)
        ui, _, sent = ui_for(model, sim)
        ui.show_page(hmi_ui.PAGE_FARM, clock())
        ui.touch(359, 253, clock())
        self.assertEqual(sent.cmds, ["status"])

    def test_a_lost_node_shows_stale_values_as_stale(self):
        model, sim, _, clock = run_sim(4, 12000)  # NODE C LOST
        ui, lcd, _ = ui_for(model, sim)
        ui.show_page(hmi_ui.PAGE_PUMP, clock())
        self.assertIn("NO CONTACT", lcd.all_text())
        self.assertIn("last known value", lcd.all_text())
        battery = [c for c in lcd.calls if c[0] == "text" and c[1].endswith(" V")]
        self.assertTrue(battery and all(c[4] == hmi_ui.GREY for c in battery), "stale battery must be grey")

    def test_demo_badge_only_in_demo_mode(self):
        model, sim, _, clock = run_sim(0, 12000)
        ui, lcd, _ = ui_for(model, sim)
        ui.render(clock())
        self.assertIn("DEMO", lcd.all_text())
        ui, lcd, _ = ui_for(model, None)
        ui.render(clock())
        self.assertNotIn("DEMO", lcd.all_text())
        self.assertIn("PRAGYA", lcd.all_text())


if __name__ == "__main__":
    unittest.main()
