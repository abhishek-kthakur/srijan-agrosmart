# Documentation

Engineering documents for SRIJAN AgroSmart: how each node is wired and powered, how the boards are built, how the
firmware is organised and where the data goes. Start with the system wiring page; the rest go deeper on one part.

## Hardware

| Document | What it covers |
|---|---|
| [system-wiring.md](hardware/system-wiring.md) | **Start here.** Node B pin map, power rails, every module's notes, the five status LEDs, breadboard routing and first power-on |
| [node-a-wiring.md](hardware/node-a-wiring.md) | Node A (field sensor): pin map, RS-485 soil probe, GPS, LoRa, status LEDs |
| [node-c-wiring-and-safety.md](hardware/node-c-wiring-and-safety.md) | Node C (water controller): pin map, signal conditioning, relay board, **electrical protection layers**, bench results |
| [node-b-power.md](hardware/node-b-power.md) | Node B on a 12.8 V LiFePO4 battery: architecture, protection, runtime estimate, bench checks |
| [node-b-perfboard.md](hardware/node-b-perfboard.md) | Moving Node B from breadboard to perfboard and a 3D-printed enclosure, step by step |
| [circuits/](circuits/) | **Reference circuits for PCB design:** one A3 sheet per node plus the HMI and a system overview, with every connection, the parts lists and PCB layout guidance |
| [drawings/](drawings/) | Ten perfboard and enclosure drawings generated from one checked data model; open `drawings/index.html` to browse them |

Each node's pin map is checked by a test against its wiring page (`tests/test_pin_map.py`, `tests/test_pin_map_nodes.py`),
the drawings are checked against Node B's `pins.h` (`tests/test_perfboard_drawings.py`), and the reference circuits
against every node's `pins.h` plus electrical rules (`tests/test_reference_circuits.py`), so the documents can not
silently drift from the firmware.

## Firmware

| Document | What it covers |
|---|---|
| [node-b-file-map.md](firmware/node-b-file-map.md) | What every Node B source file does and what it may depend on (enforced by `tools/check_includes.py`) |
| [node-b-bench-test.md](firmware/node-b-bench-test.md) | What Node B prints when the ESP32 runs alone, so a bare-board test can be judged |

The radio protocol shared by all nodes lives in [`libraries/AgroSmart_Common`](../libraries/AgroSmart_Common/), and the link
security design in [`libraries/SRIJAN_Security/docs/DESIGN.md`](../libraries/SRIJAN_Security/docs/DESIGN.md).

## Cloud

| Document | What it covers |
|---|---|
| [supabase-schema.md](cloud/supabase-schema.md) | Database tables for farm profiles, sensor records, decisions, irrigation events, system logs and node health |

## Operator display

[hmi/](hmi/) holds the key screens of the PRAGYA touch display, one per situation (normal, irrigating, settling, rain
lock, pump node lost, faults, no link). They are rendered from the real display code by `tools/render_hmi_screens.py`;
`--all` renders every page of every scene. The display code and its setup are in
[`AgroSmart_PicoHMI`](../AgroSmart_PicoHMI/).
