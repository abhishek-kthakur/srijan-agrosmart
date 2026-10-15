#!/usr/bin/env python3
"""Fail if the three copies of the shared protocol headers have drifted apart.

enums.h, structs.h and lora_protocol.h are copied into AgroSmart_NodeA/B/C because
each Arduino sketch must be self-contained. A field added in only one copy
silently breaks the radio link (packed structs of different sizes), so CI and the
pre-commit habit run this check.

The comparison is on meaning, not formatting: comments are removed and all
whitespace is collapsed, so brace style or line endings never cause a failure.

    python tools/check_shared_headers.py
"""
import difflib
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
NODES = ["AgroSmart_NodeA", "AgroSmart_NodeB", "AgroSmart_NodeC"]
HEADERS = ["enums.h", "structs.h", "lora_protocol.h"]


def normalise(text):
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)      # block comments
    text = re.sub(r"//[^\n]*", " ", text)                    # line comments
    tokens = re.findall(r"[A-Za-z_][A-Za-z0-9_]*|0[xX][0-9A-Fa-f]+|\d+\.?\d*[fFuUlL]*|\S", text)
    return tokens


def main():
    bad = 0
    for h in HEADERS:
        copies = {}
        for n in NODES:
            path = os.path.join(ROOT, n, h)
            with open(path, encoding="utf-8", errors="replace") as f:
                copies[n] = normalise(f.read())
        ref_node = NODES[0]
        for n in NODES[1:]:
            if copies[n] != copies[ref_node]:
                bad += 1
                print("MISMATCH %s: %s differs from %s" % (h, n, ref_node))
                sm = difflib.SequenceMatcher(None, copies[ref_node], copies[n], autojunk=False)
                shown = 0
                for tag, i1, i2, j1, j2 in sm.get_opcodes():
                    if tag == "equal":
                        continue
                    print("   %-8s %s: %s  |  %s: %s" % (
                        tag, ref_node, " ".join(copies[ref_node][i1:i2])[:80],
                        n, " ".join(copies[n][j1:j2])[:80]))
                    shown += 1
                    if shown >= 6:
                        break
    if bad:
        print("\nShared headers are out of sync. Edit one copy, then copy it to the other two.")
        return 1
    print("Shared headers identical across %s (%s)." % (", ".join(NODES), ", ".join(HEADERS)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
