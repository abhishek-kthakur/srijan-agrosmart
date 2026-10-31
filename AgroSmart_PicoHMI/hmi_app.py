"""
hmi_app.py - the HMI main loop, shared by main.py (real Node B) and hmi_demo.py (simulated Node B).

Every POLL_MS: read the link, read the touch panel, and redraw what changed (at least every
REFRESH_MS, so ages and timeouts move even when no frame arrives).
"""

import time
import hmi_model
from hmi_ui import HMI

POLL_MS = 20
REFRESH_MS = 500
STATUS_RETRY_MS = 15000  # ask again for the farm profile until it has arrived
RELEASE_POLLS = 3  # polls without a touch before the next tap counts (one press = one tap)

_mono = 0
_last = None


def now_ms():
    """Milliseconds since start that never wrap (time.ticks_ms wraps after about 12 days)."""
    global _mono, _last
    t = time.ticks_ms()
    if _last is not None:
        _mono += time.ticks_diff(t, _last)
    _last = t
    return _mono


def run(lcd, touch, link, demo=None):
    model = hmi_model.Model()
    actions = {"irrigate": link.irrigate_now, "stop": link.emergency_stop, "status": link.status_request}
    ui = HMI(lcd, model, actions, lambda a, b: a - b, demo)
    t = now_ms()
    link.status_request()  # Node B answers with the farm profile; health follows on its own
    last_status = t
    ui.render(t)
    last_render = t
    released = RELEASE_POLLS
    while True:
        t = now_ms()
        changed = False
        for ev in link.poll():
            model.update(ev, getattr(link, "last_" + ev), t)
            changed = True
        ui.link_stats = (link.packets_ok, link.packets_bad)
        if model.config is None and t - last_status >= STATUS_RETRY_MS:
            link.status_request()
            last_status = t
        p = touch.point()
        if p is None:
            released += 1
        else:
            if released >= RELEASE_POLLS:
                hit = ui.touch(p[0], p[1], t)
                print("touch %d,%d%s" % (p[0], p[1], "" if hit else " (no button)"))
                last_render = t
            released = 0
        if changed or t - last_render >= REFRESH_MS:
            ui.render(t)
            last_render = t
        time.sleep_ms(POLL_MS)
