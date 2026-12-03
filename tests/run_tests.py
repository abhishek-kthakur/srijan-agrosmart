#!/usr/bin/env python3
"""Build and run all host (PC) tests. No hardware or ESP32 toolchain needed.

    python tests/run_tests.py            # run everything
    python tests/run_tests.py gps        # only tests whose name contains "gps"

C++ tests compile the REAL firmware source files against the fake Arduino layer
in tests/stubs. Exit status is non-zero if anything fails (CI-friendly).
"""
import os
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
BUILD = os.path.join(ROOT, "tests", "build")

STUBS = "tests/stubs"
COMMON = "libraries/AgroSmart_Common/src"      # shared wire contract, on every test's include path

# (name, [sources], [include dirs])  - paths relative to the repository root
CPP_TESTS = [
    ("nodeA/soil_stale",
     ["tests/nodeA/test_soil_stale.cpp", "AgroSmart_NodeA/soil_stale.cpp"],
     [STUBS, "AgroSmart_NodeA"]),
    ("nodeA/gps_core",
     ["tests/nodeA/test_gps_core.cpp", "AgroSmart_NodeA/gps_core.cpp"],
     [STUBS, "AgroSmart_NodeA"]),
    ("nodeB/irrigation_ledger",
     ["tests/nodeB/test_irrigation_ledger.cpp", "AgroSmart_NodeB/irrigation_ledger.cpp"],
     [STUBS, "AgroSmart_NodeB"]),
    ("srijan/aes_gcm",
     ["tests/srijan/test_aes_gcm.cpp", "libraries/SRIJAN_Security/src/srijan_aes_gcm.cpp"],
     [STUBS, "tests/srijan", "libraries/SRIJAN_Security/src"], ["-DSRIJAN_WITH_SOFT_AES=1"]),
    ("srijan/core",
     ["tests/srijan/test_srijan_core.cpp", "libraries/SRIJAN_Security/src/srijan.cpp",
      "libraries/SRIJAN_Security/src/srijan_aes_gcm.cpp"],
     [STUBS, "libraries/SRIJAN_Security/src"], ["-DSRIJAN_WITH_SOFT_AES=1"]),
    ("srijan/challenge",
     ["tests/srijan/test_srijan_challenge.cpp", "libraries/SRIJAN_Security/src/srijan_challenge.cpp"],
     [STUBS, "libraries/SRIJAN_Security/src"]),
    ("nodeC/idle_guard",
     ["tests/nodeC/test_idle_guard.cpp", "AgroSmart_NodeC/idle_guard.cpp"],
     [STUBS, "AgroSmart_NodeC"]),
    ("nodeB/ack_tracker",
     ["tests/nodeB/test_ack_tracker.cpp", "AgroSmart_NodeB/ack_tracker.cpp"],
     [STUBS, "AgroSmart_NodeB"]),
    ("nodeB/cloud_http",
     ["tests/nodeB/test_cloud_http.cpp"],
     [STUBS, "AgroSmart_NodeB"]),
    ("nodeB/led_logic",
     ["tests/nodeB/test_led_logic.cpp", "AgroSmart_NodeB/led_logic.cpp"],
     [STUBS, "AgroSmart_NodeB"]),
    ("nodeB/decision_core",
     ["tests/nodeB/test_decision_core.cpp", "AgroSmart_NodeB/decision_core.cpp",
      "AgroSmart_NodeB/irrigation_ledger.cpp"],
     [STUBS, "AgroSmart_NodeB"]),
    ("nodeB/manual_stop",
     ["tests/nodeB/test_manual_stop.cpp", "AgroSmart_NodeB/manual_stop.cpp"],
     [STUBS, "AgroSmart_NodeB"]),
]

PY_TESTS = [
    "AgroSmart_PicoHMI/tests/test_confirm.py",
    "AgroSmart_PicoHMI/tests/test_hmi.py",
    "tests/test_pin_map.py",
    "tests/test_pin_map_nodes.py",
    "tests/test_perfboard_drawings.py",
    "tests/test_reference_circuits.py",
    "tests/test_uart_contract.py",
    "tests/test_cross_node_constants.py",
    "tools/check_includes.py",
]

CXX = os.environ.get("CXX", "g++")


def run_cpp(name, sources, includes, flags=()):
    os.makedirs(BUILD, exist_ok=True)
    exe = os.path.join(BUILD, name.replace("/", "_") + (".exe" if os.name == "nt" else ""))
    cmd = [CXX, "-std=c++14", "-Wall", "-Wextra", "-Werror", "-O1", "-g"] + list(flags)
    for inc in list(includes) + [COMMON]:
        cmd += ["-I", os.path.join(ROOT, inc)]
    cmd += [os.path.join(ROOT, s) for s in sources] + ["-o", exe]
    comp = subprocess.run(cmd, capture_output=True, text=True)
    if comp.returncode != 0:
        print(comp.stdout + comp.stderr)
        return False
    res = subprocess.run([exe], capture_output=True, text=True)
    print(res.stdout, end="")
    if res.stderr:
        print(res.stderr, end="")
    return res.returncode == 0


def run_py(path):
    res = subprocess.run([sys.executable, "-I", os.path.join(ROOT, path)],
                         capture_output=True, text=True)
    out = res.stdout + res.stderr
    print(out, end="" if out.endswith("\n") else "\n")
    return res.returncode == 0


def main():
    pattern = sys.argv[1] if len(sys.argv) > 1 else ""
    failed = []
    ran = 0
    for entry in CPP_TESTS:
        name, sources, includes = entry[0], entry[1], entry[2]
        flags = entry[3] if len(entry) > 3 else []
        if pattern in name:
            print("=== %s" % name)
            ran += 1
            if not run_cpp(name, sources, includes, flags):
                failed.append(name)
    for path in PY_TESTS:
        if pattern in path:
            print("=== %s" % path)
            ran += 1
            if not run_py(path):
                failed.append(path)
    print("\n%d test program(s) run, %d failed" % (ran, len(failed)))
    for f in failed:
        print("  FAILED:", f)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
