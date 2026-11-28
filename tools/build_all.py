#!/usr/bin/env python3
"""Compile every firmware variant and print a size table. Fails on any error or warning.

    python tools/build_all.py                 # everything (about 15-30 min cold, minutes warm)
    python tools/build_all.py --only NodeB    # variants whose name contains the text (repeatable)
    python tools/build_all.py --jobs 2        # compile this many variants in parallel (default 2)
    python tools/build_all.py --partition min_spiffs   # size the firmware against a 1.9 MB app partition

Variants: each node with SRIJAN_ENABLED 0 and 1, Node B in bench-simulation mode, plus the Node B bring-up sketch.
Build caches live under the system temp folder, so a repeat run only recompiles what changed.

Environment: ARDUINO_CLI overrides the arduino-cli location; ARDUINO_LIBRARIES the sketchbook
libraries folder (default: <repo>/libraries, which is the Arduino sketchbook).
"""
import argparse
import concurrent.futures
import os
import re
import subprocess
import sys
import tempfile
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
FQBN = "esp32:esp32:esp32"
FQBN_FULL = FQBN             # FQBN plus any --partition option (set in main)
FLASH_MAX = 1310720          # default 'huge-less' app partition of the generic ESP32 profile

SRIJAN_ON = "compiler.cpp.extra_flags=-DSRIJAN_ENABLED=1"
BENCH_ON = "compiler.cpp.extra_flags=-DDEVELOPMENT_MODE"   # Node B simulation: fake Node A and Node C
SIMA_ON = "compiler.cpp.extra_flags=-DSIMULATED_NODE_A"    # Node B with a fake Node A only: real radio + Node C

VARIANTS = [
    # (name, sketch folder, extra --build-property or None)
    ("NodeA-plain", "AgroSmart_NodeA", None),
    ("NodeA-SRIJAN", "AgroSmart_NodeA", SRIJAN_ON),
    ("NodeB-plain", "AgroSmart_NodeB", None),
    ("NodeB-SRIJAN", "AgroSmart_NodeB", SRIJAN_ON),
    ("NodeB-BENCH", "AgroSmart_NodeB", BENCH_ON),
    ("NodeB-SIMA", "AgroSmart_NodeB", SIMA_ON),
    ("NodeC-plain", "AgroSmart_NodeC", None),
    ("NodeC-SRIJAN", "AgroSmart_NodeC", SRIJAN_ON),
    ("BringUp-NodeB", "AgroSmart_BringUp_NodeB", None),
]


def find_cli():
    env = os.environ.get("ARDUINO_CLI")
    if env and os.path.exists(env):
        return env
    candidates = [
        os.path.join(os.environ.get("LOCALAPPDATA", ""), "Programs", "Arduino IDE", "resources", "app",
                     "lib", "backend", "resources", "arduino-cli.exe"),
        "arduino-cli",
    ]
    for c in candidates:
        if c == "arduino-cli" or os.path.exists(c):
            return c
    return "arduino-cli"


def build(variant, cli, libraries, cache_root):
    name, sketch, prop = variant
    cmd = [cli, "compile", "--fqbn", FQBN_FULL, "--libraries", libraries,
           "--build-path", os.path.join(cache_root, name), os.path.join(ROOT, sketch)]
    if prop:
        cmd[2:2] = ["--build-property", prop]
    t0 = time.time()
    res = subprocess.run(cmd, capture_output=True, text=True)
    text = res.stdout + res.stderr
    problems = [ln for ln in text.splitlines()
                if re.search(r"\berror\b|fatal error|warning:|Error during build", ln)]
    flash = re.search(r"Sketch uses (\d+) bytes \((\d+)%\)", text)
    ram = re.search(r"Global variables use (\d+) bytes \((\d+)%\)", text)
    return {
        "name": name,
        "ok": res.returncode == 0 and not problems and flash is not None,
        "flash": int(flash.group(1)) if flash else None,
        "flash_pct": int(flash.group(2)) if flash else None,
        "ram": int(ram.group(1)) if ram else None,
        "secs": time.time() - t0,
        "problems": problems[:12],
    }


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--only", action="append", default=[], help="build only variants containing this text")
    ap.add_argument("--jobs", type=int, default=2)
    ap.add_argument("--partition", help="Arduino partition scheme to build with, e.g. min_spiffs or huge_app "
                                        "(default: the board's default 1.31 MB app partition)")
    args = ap.parse_args()
    global FQBN_FULL
    if args.partition:
        FQBN_FULL = FQBN + ":PartitionScheme=" + args.partition

    cli = find_cli()
    libraries = os.environ.get("ARDUINO_LIBRARIES", os.path.join(ROOT, "libraries"))
    cache_root = os.path.join(tempfile.gettempdir(), "agrosmart_build" + ("_" + args.partition if args.partition else ""))
    os.makedirs(cache_root, exist_ok=True)

    chosen = [v for v in VARIANTS if not args.only or any(o.lower() in v[0].lower() for o in args.only)]
    if not chosen:
        print("no variant matches", args.only)
        return 2

    print("Building %d variant(s) with %s\n" % (len(chosen), cli))
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        results = list(pool.map(lambda v: build(v, cli, libraries, cache_root), chosen))

    print("%-15s %-6s %12s %6s %10s %7s" % ("variant", "status", "flash bytes", "flash", "RAM bytes", "secs"))
    bad = 0
    for r in results:
        if not r["ok"]:
            bad += 1
        print("%-15s %-6s %12s %5s%% %10s %7.0f" % (
            r["name"], "ok" if r["ok"] else "FAIL",
            r["flash"] if r["flash"] is not None else "-",
            r["flash_pct"] if r["flash_pct"] is not None else "-",
            r["ram"] if r["ram"] is not None else "-", r["secs"]))
        for p in r["problems"]:
            print("      ", p)
        if r["flash"] is not None and r["flash"] > FLASH_MAX * 0.92:
            print("       WARNING: flash above 92 % - little headroom left for OTA or growth")
    print("\n%d of %d variants built cleanly" % (len(results) - bad, len(results)))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
