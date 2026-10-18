#!/usr/bin/env python3
"""Source hygiene check for every tracked text file.

    python tools/lint_sources.py          # report problems, exit 1 if any
    python tools/lint_sources.py --fix    # repair the mechanical ones in place

Checks (all tracked .ino .cpp .h .py .md .yml .yaml .sql .json .txt .properties files):
  * LF line endings (no CRLF)           * no tab characters in code (.ino .cpp .h .py)
  * no trailing whitespace              * the file ends with exactly one newline
  * no merge-conflict markers           * no NUL bytes or other control characters
  * source lines longer than 160 characters are reported (a warning, not an error)

--fix converts CRLF to LF, expands tabs to four spaces, strips trailing whitespace and normalises
the final newline. It never touches anything else.
"""
import os
import re
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
TEXT_EXT = {".ino", ".cpp", ".h", ".py", ".md", ".yml", ".yaml", ".sql", ".json", ".txt", ".properties", ".inc"}
CODE_EXT = {".ino", ".cpp", ".h", ".py", ".inc"}
LONG_LINE = 160
CONFLICT = re.compile(r"^(<<<<<<< |=======$|>>>>>>> )")
SKIP_PREFIXES = ("libraries/",)          # third-party libraries are not ours to reformat
KEEP = ("libraries/SRIJAN_Security/", "libraries/AgroSmart_Common/")    # ... except our own
GENERATED = ("tests/srijan/gcm_vectors.inc",)    # machine-written data, long lines are expected


def tracked_files():
    out = subprocess.run(["git", "ls-files"], cwd=ROOT, capture_output=True, text=True, check=True).stdout
    for rel in out.splitlines():
        ext = os.path.splitext(rel)[1].lower()
        if ext not in TEXT_EXT:
            continue
        if rel.startswith(SKIP_PREFIXES) and not rel.startswith(KEEP):
            continue
        if rel in GENERATED:
            continue
        if os.path.exists(os.path.join(ROOT, rel)):
            yield rel


def check(rel, data, ext):
    """Return (errors, warnings) as lists of strings."""
    errors, warnings = [], []
    if b"\x00" in data:
        errors.append("%s: contains a NUL byte" % rel)
        return errors, warnings
    text = data.decode("utf-8", errors="replace")
    if "\r" in text:
        errors.append("%s: CRLF line endings" % rel)
    lines = text.replace("\r\n", "\n").split("\n")
    if text and not text.endswith("\n"):
        errors.append("%s: no newline at end of file" % rel)
    elif text.endswith("\n\n"):
        errors.append("%s: more than one newline at end of file" % rel)
    for n, line in enumerate(lines, 1):
        if ext in CODE_EXT and "\t" in line:
            errors.append("%s:%d: tab character" % (rel, n))
        if line != line.rstrip():
            errors.append("%s:%d: trailing whitespace" % (rel, n))
        if CONFLICT.match(line) and ext in CODE_EXT | {".md"}:
            errors.append("%s:%d: merge-conflict marker" % (rel, n))
        if re.search(r"[\x01-\x08\x0b\x0c\x0e-\x1f]", line):
            errors.append("%s:%d: control character" % (rel, n))
        if ext in CODE_EXT and len(line) > LONG_LINE:
            warnings.append("%s:%d: line is %d characters" % (rel, n, len(line)))
    return errors, warnings


def fix(data, ext):
    text = data.decode("utf-8", errors="replace").replace("\r\n", "\n").replace("\r", "\n")
    lines = text.split("\n")
    fixed = []
    for line in lines:
        if ext in CODE_EXT:
            line = line.expandtabs(4)
        fixed.append(line.rstrip())
    while fixed and fixed[-1] == "":
        fixed.pop()
    return ("\n".join(fixed) + "\n").encode("utf-8")


def main():
    do_fix = "--fix" in sys.argv
    n_err = n_warn = n_fixed = 0
    for rel in tracked_files():
        path = os.path.join(ROOT, rel)
        ext = os.path.splitext(rel)[1].lower()
        with open(path, "rb") as f:
            data = f.read()
        if do_fix:
            new = fix(data, ext)
            if new != data:
                with open(path, "wb") as f:
                    f.write(new)
                n_fixed += 1
                data = new
        errors, warnings = check(rel, data, ext)
        for e in errors:
            print("ERROR  ", e)
        for w in warnings:
            print("warning", w)
        n_err += len(errors)
        n_warn += len(warnings)
    if do_fix:
        print("repaired %d file(s)" % n_fixed)
    print("%d error(s), %d warning(s)" % (n_err, n_warn))
    return 1 if n_err else 0


if __name__ == "__main__":
    sys.exit(main())
