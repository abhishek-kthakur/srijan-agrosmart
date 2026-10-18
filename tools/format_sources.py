#!/usr/bin/env python3
"""Format (or check the formatting of) all project C/C++ sources with clang-format.

    python tools/format_sources.py           # rewrite files in place
    python tools/format_sources.py --check   # exit 1 if any file would change (use in CI)

The style is .clang-format in the repository root. Only our own sources are touched: the three
nodes, the bring-up sketch, the tests and libraries/SRIJAN_Security (never third-party libraries).

clang-format is found, in order, via the CLANG_FORMAT environment variable, the PATH, or the Python
wheel (pip install clang-format==18.1.8; use the same version everywhere so output is identical).
"""
import os
import shutil
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
EXT = (".ino", ".cpp", ".h", ".inc")
OWN = ("AgroSmart_NodeA/", "AgroSmart_NodeB/", "AgroSmart_NodeC/", "AgroSmart_BringUp_NodeB/",
       "tests/", "libraries/SRIJAN_Security/", "libraries/AgroSmart_Common/")
SKIP = ("tests/build/", "tests/srijan/gcm_vectors.inc")   # generated data


def find_clang_format():
    env = os.environ.get("CLANG_FORMAT")
    if env and os.path.exists(env):
        return env
    found = shutil.which("clang-format")
    if found:
        return found
    try:
        import clang_format  # noqa: F401
        base = os.path.dirname(clang_format.__file__)
        for cand in (os.path.join(base, "data", "bin", "clang-format.exe"),
                     os.path.join(base, "data", "bin", "clang-format")):
            if os.path.exists(cand):
                return cand
    except ImportError:
        pass
    return None


def project_files():
    out = subprocess.run(["git", "ls-files"], cwd=ROOT, capture_output=True, text=True, check=True).stdout
    for rel in out.splitlines():
        if rel.lower().endswith(EXT) and rel.startswith(OWN) and not rel.startswith(SKIP):
            if os.path.exists(os.path.join(ROOT, rel)):
                yield rel


def main():
    check = "--check" in sys.argv
    exe = find_clang_format()
    if not exe:
        print("clang-format not found. Install it with: python -m pip install clang-format==18.1.8")
        return 2
    files = list(project_files())
    bad = []
    for rel in files:
        cmd = [exe, "-style=file:" + os.path.join(ROOT, ".clang-format"), "--assume-filename=x.cpp"]
        path = os.path.join(ROOT, rel)
        if check:
            res = subprocess.run(cmd + ["--dry-run", "--Werror", path], capture_output=True, text=True)
            if res.returncode != 0:
                bad.append(rel)
        else:
            subprocess.run(cmd + ["-i", path], check=True)
    if check:
        for rel in bad:
            print("needs formatting:", rel)
        print("%d of %d file(s) need formatting" % (len(bad), len(files)))
        return 1 if bad else 0
    print("formatted %d file(s)" % len(files))
    return 0


if __name__ == "__main__":
    sys.exit(main())
