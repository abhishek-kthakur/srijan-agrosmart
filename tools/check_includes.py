#!/usr/bin/env python3
"""Check how the firmware files are linked together (the include graph of each node).

    python tools/check_includes.py

Rules, per node folder (AgroSmart_NodeA / B / C):

  1. Every quoted #include resolves: to a file in the same node, to a shared library header
     (libraries/AgroSmart_Common, libraries/SRIJAN_Security), or to a known third-party / local-secret
     header listed below. A typo or a deleted file is caught here, not at the compiler.
  2. "Pure logic" modules (the ones unit-tested on a PC) include only the C standard library, their own
     header, other pure modules and the shared protocol headers. If one of them starts to include
     Arduino, FreeRTOS, WiFi or a task header, it can no longer be tested without hardware.
  3. No include cycles between the node's own headers.
  4. No orphan headers: every header is included by at least one file of the node.
  5. Node B only: docs/firmware/node-b-file-map.md names every source file in backticks, so the map can not go stale.
"""
import os
import re
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
SHARED_DIRS = ["libraries/AgroSmart_Common/src", "libraries/SRIJAN_Security/src"]
SHARED_PROTOCOL = {"enums.h", "structs.h", "lora_protocol.h"}

# Quoted includes that are allowed to be missing from the repository: untracked local files and
# headers that come from third-party libraries or the ESP32 core.
EXTERNAL = {
    "secrets.h", "srijan_keys.h", "DFRobot_RainfallSensor.h", "RTClib.h", "esp_random.h",
}

# Modules that must stay free of platform code (module name = file name without extension).
PURE = {
    "AgroSmart_NodeA": {"soil_stale"},
    "AgroSmart_NodeB": {"decision_core", "irrigation_ledger", "ack_tracker", "manual_stop", "led_logic", "cloud_http", "cloud_types"},
    "AgroSmart_NodeC": {"idle_guard"},
}
PURE_STD_HEADERS = {"stdint.h", "stddef.h", "stdbool.h", "string.h", "math.h", "limits.h"}

FILE_MAP = {"AgroSmart_NodeB": "docs/firmware/node-b-file-map.md"}

INCLUDE = re.compile(r'^\s*#\s*include\s+([<"])([^>"]+)[>"]', re.M)
SOURCE_EXT = (".h", ".cpp", ".ino")


def tracked(prefix):
    out = subprocess.run(["git", "ls-files", prefix], cwd=ROOT, capture_output=True, text=True, check=True).stdout
    return [p for p in out.splitlines() if os.path.exists(os.path.join(ROOT, p))]


def read(rel):
    with open(os.path.join(ROOT, rel), encoding="utf-8", errors="replace") as f:
        return f.read()


def includes_of(rel):
    return [(kind, name) for kind, name in INCLUDE.findall(read(rel))]


def check_node(node):
    errors = []
    files = [p for p in tracked(node + "/") if p.endswith(SOURCE_EXT) and p.count("/") == 1]
    names = {os.path.basename(p) for p in files}
    shared = set()
    for d in SHARED_DIRS:
        shared |= {os.path.basename(p) for p in tracked(d + "/")}

    graph, included_by = {}, {n: set() for n in names}
    for rel in files:
        base = os.path.basename(rel)
        graph[base] = set()
        for kind, name in includes_of(rel):
            if kind != '"':
                continue
            if name in names:
                graph[base].add(name)
                included_by[name].add(base)
            elif name not in shared and name not in EXTERNAL:
                errors.append("%s: includes \"%s\" which is not in the node, the shared libraries or the allowed list" % (rel, name))

    # Rule 2: pure modules stay pure.
    pure = PURE.get(node, set())
    for rel in files:
        stem = os.path.splitext(os.path.basename(rel))[0]
        if stem not in pure:
            continue
        for kind, name in includes_of(rel):
            ok = (kind == "<" and name in PURE_STD_HEADERS) or (
                kind == '"' and (os.path.splitext(name)[0] in pure or name in SHARED_PROTOCOL))
            if not ok:
                errors.append("%s: pure-logic module includes %s%s%s (keep it testable without hardware)"
                              % (rel, kind, name, ">" if kind == "<" else '"'))

    # Rule 3: cycles between headers.
    state = {}

    def visit(n, trail):
        state[n] = 1
        for m in sorted(graph.get(n, ())):
            if not m.endswith(".h"):
                continue
            if state.get(m) == 1:
                errors.append("%s: include cycle %s" % (node, " -> ".join(trail + [n, m])))
            elif m not in state:
                visit(m, trail + [n])
        state[n] = 2

    for n in sorted(graph):
        if n.endswith(".h") and n not in state:
            visit(n, [])

    # Rule 4: orphan headers.
    for n in sorted(names):
        if n.endswith(".h") and not included_by[n]:
            errors.append("%s/%s: header is not included by any file of the node" % (node, n))

    # Rule 5: the file map names every source file.
    if node in FILE_MAP:
        if not os.path.exists(os.path.join(ROOT, FILE_MAP[node])):
            errors.append("%s: file map %s does not exist" % (node, FILE_MAP[node]))
        else:
            doc = read(FILE_MAP[node])
            for rel in files:
                if "`%s`" % os.path.basename(rel) not in doc:
                    errors.append("%s: %s is not described in %s" % (node, os.path.basename(rel), FILE_MAP[node]))
    return errors, len(files)


def main():
    all_errors, total = [], 0
    for node in ("AgroSmart_NodeA", "AgroSmart_NodeB", "AgroSmart_NodeC"):
        errors, count = check_node(node)
        total += count
        all_errors += errors
    for e in all_errors:
        print("ERROR  " + e)
    if all_errors:
        print("%d include problem(s) in %d files" % (len(all_errors), total))
        return 1
    print("Include graph OK: %d source files, no unresolved include, no cycle, no orphan header, "
          "pure-logic modules clean." % total)
    return 0


if __name__ == "__main__":
    sys.exit(main())
