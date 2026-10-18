#!/usr/bin/env python3
"""Fail if a node folder carries its own copy of a shared protocol header.

enums.h, structs.h and lora_protocol.h live ONLY in libraries/AgroSmart_Common/src/ and every
node picks them up from there. A stray copy inside a node folder would silently shadow the
library for that node (a sketch's own folder is searched first), so one node could be built
against a different packet layout than the others and the radio link would break without a
compile error.

    python tools/check_shared_headers.py
"""
import os
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
LIBRARY = os.path.join("libraries", "AgroSmart_Common", "src")
NODES = ["AgroSmart_NodeA", "AgroSmart_NodeB", "AgroSmart_NodeC", "AgroSmart_BringUp_NodeB"]
HEADERS = ["enums.h", "structs.h", "lora_protocol.h"]


def main():
    bad = 0
    for h in HEADERS:
        if not os.path.isfile(os.path.join(ROOT, LIBRARY, h)):
            print("MISSING  %s" % os.path.join(LIBRARY, h))
            bad += 1
    for node in NODES:
        for h in HEADERS:
            if os.path.exists(os.path.join(ROOT, node, h)):
                print("SHADOW   %s/%s would override the shared copy in %s" % (node, h, LIBRARY))
                bad += 1
    if bad:
        return 1
    print("Shared protocol headers: one copy in %s, none in the node folders." % LIBRARY.replace(os.sep, "/"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
