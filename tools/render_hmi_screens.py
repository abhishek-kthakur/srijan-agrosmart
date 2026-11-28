"""
Render the Pico HMI screens to PNG images on a PC, from simulated Node B data.

    python -I tools/render_hmi_screens.py [output_dir]          # the documented screens (docs/hmi)
    python -I tools/render_hmi_screens.py --all [output_dir]    # every page of every scene

It runs the real AgroSmart_PicoHMI code (pilink parser, hmi_model, hmi_ui) against the demo simulator
(hmi_sim.py) and draws into an image instead of the display, one image per page and scene. The text
is drawn in a PC font inside the display's 8-pixel character cells, so spacing and layout match the
display; the letter shapes do not.
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
sys.path.insert(0, os.path.join(ROOT, "AgroSmart_PicoHMI", "tests"))
import fakes  # noqa: E402

fakes.install_micropython_stubs()
import pilink  # noqa: E402
import hmi_model  # noqa: E402
import hmi_sim  # noqa: E402
import hmi_ui  # noqa: E402


def rgb565_to_rgb(c):
    return (((c >> 11) & 0x1F) * 255 // 31, ((c >> 5) & 0x3F) * 255 // 63, (c & 0x1F) * 255 // 31)


class ImageLCD(fakes.RecordingLCD):
    def __init__(self):
        super().__init__()
        self.img = Image.new("RGB", (self.width, self.height))
        self.draw = ImageDraw.Draw(self.img)
        self.fonts = {}

    def fill_rect(self, x, y, w, h, c):
        super().fill_rect(x, y, w, h, c)
        if w > 0 and h > 0:
            self.draw.rectangle((x, y, x + w - 1, y + h - 1), fill=rgb565_to_rgb(c))

    def text(self, s, x, y, fg, bg, size=1):
        super().text(s, x, y, fg, bg, size)
        cell = 8 * size
        self.draw.rectangle((x, y, x + len(s) * cell - 1, y + cell - 1), fill=rgb565_to_rgb(bg))
        font = self.fonts.get(size)
        if font is None:
            font = self.fonts[size] = ImageFont.load_default(size=int(cell * 1.15))
        for i, ch in enumerate(s):
            l, t, r, b = font.getbbox(ch)
            self.draw.text((x + i * cell + (cell - (r - l)) // 2 - l, y + (cell - (b - t)) // 2 - t), ch,
                           font=font, fill=rgb565_to_rgb(fg))


def build(scene_index, at_ms=12000, commands=()):
    """A model fed by the simulator from scene start for at_ms; returns (model, sim, link, clock)."""
    clock = fakes.Clock(0)
    sim = hmi_sim.Simulator(0)
    if scene_index:
        sim._enter(scene_index, 0)
    uart = hmi_sim.SimUart(sim, clock)
    link = pilink.PiLink(uart=uart)
    model = hmi_model.Model()
    for _ in range(0, at_ms, 250):
        clock.advance(250)
        for ev in link.poll():
            model.update(ev, getattr(link, "last_" + ev), clock())
        for at, cmd in commands:
            if at == clock():
                link.send_command(cmd)
    return model, sim, link, clock


def render(model, sim, link, clock, page, demo=True):
    lcd = ImageLCD()
    actions = {"irrigate": link.irrigate_now, "stop": link.emergency_stop, "status": link.status_request}
    ui = hmi_ui.HMI(lcd, model, actions, lambda a, b: a - b, demo=sim if demo else None)
    ui.link_stats = (link.packets_ok, link.packets_bad)
    ui.page = page
    ui.render(clock())
    return lcd, ui


# The screens kept in docs/hmi: one telling page per scene. Every page is still rendered and checked for
# layout problems; --all also saves them.
DOC_SCREENS = {
    "0_no_link_home.png", "1_all_normal_home.png", "1_all_normal_soil.png", "2_irrigating_pump.png",
    "3_settling_home.png", "4_rain_lock_air.png", "5_node_c_lost_pump.png", "6_faults_sys.png",
}


def main():
    args = [a for a in sys.argv[1:] if a != "--all"]
    save_all = "--all" in sys.argv[1:]
    out = args[0] if args else os.path.join(ROOT, "docs", "hmi")
    os.makedirs(out, exist_ok=True)
    problems = 0
    for si, (scene, _) in enumerate(hmi_sim.PHASES):
        model, sim, link, clock = build(si)
        for page, (tab, _) in enumerate(hmi_ui.TABS):
            lcd, _ = render(model, sim, link, clock, page)
            name = "%d_%s_%s.png" % (si + 1, scene.lower().replace(" ", "_"), tab.lower())
            if save_all or name in DOC_SCREENS:
                lcd.img.save(os.path.join(out, name))
            for e in lcd.errors:
                problems += 1
                print("%s: %s" % (name, e))
    # no link at all (Node B not connected)
    lcd, _ = render(hmi_model.Model(), None, pilink.PiLink(uart=hmi_sim.SimUart(hmi_sim.Simulator(0), lambda: 0)),
                    fakes.Clock(0), 0, demo=False)
    lcd.img.save(os.path.join(out, "0_no_link_home.png"))
    print("screens written to %s (%d problems)" % (out, problems))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
