# Node B perfboard drawings

Ten A3 sheets (SVG, vector, 420 x 297 mm) drawn from one data model by `tools/gen_perfboard_drawings.py`. Open them in
any browser (zoom as far as you like) or print on A3. Sheet PB-10 is a true 1 : 1 template.

| Sheet | What it shows | Scale |
|---|---|---|
| `PB-01_top_view.svg` | component side: board, zones, RF keep-out, every module, connector and pad, heights, notes | 1.75 : 1 |
| `PB-02_bottom_view.svg` | solder side (mirrored): every wire, colour-coded by net, with the buses and test points | 1.75 : 1 |
| `PB-03_elevations.svg` | front and right elevations with the heights of every part and the standoff gap | 2 : 1 |
| `PB-04_enclosure.svg` | enclosure plan (wall openings, lid parts) and section A-A through the ESP32 | 1.3 : 1 |
| `PB-05_exploded_view.svg` | isometric exploded view: base, standoffs, perfboard with modules, lid | about 0.6 : 1 |
| `PB-06_system_block.svg` | which part talks to which, on which pins, and what is exposed to the weather | - |
| `PB-07_power_schematic.svg` | battery to every rail: fuse, isolator, protection, two buck converters, test points | - |
| `PB-08_harness.svg` | every connector J1 to J10 and the antenna: pins, mate, cable, notes | - |
| `PB-09_migration_steps.svg` | the board coloured by the build step, with the test for each step | 1.75 : 1 |
| `PB-10_template_1to1.svg` | 1 : 1 placement and drilling template | 1 : 1 |

## One data model, checked

All sheets are generated from the tables at the top of the script (module footprints, pad positions, heights, nets and
wires). `python tools/gen_perfboard_drawings.py` redraws everything and runs a wiring check: no wire within 1 mm of a pad
of another net, no two nets running side by side, nothing outside the board or over a mounting hole. A wire may cross
another (insulated wire). `tests/test_perfboard_drawings.py` also checks that the ESP32 pad of every signal is the GPIO
in `pins.h`, that no strapping, flash or console pin is used, that every wire ends on a pad or a junction of its own
net, and that every connected pad has a wire.

## What is typical and must be confirmed

Module outlines, heights and pin positions are typical for the boards named (a 30-pin DOIT DevKit, the Adafruit-style
PCA9685, an LM2596-class buck module, a ZS-042-style DS3231). **Measure the real parts, change the tables, regenerate.**
The wiring is a recommended route, not the only one; the nets are exact.
