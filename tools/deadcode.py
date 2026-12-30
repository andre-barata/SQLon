#!/usr/bin/env python3
"""deadcode.py - which functions in this program does nothing call?

The compiler cannot tell us. Every module here is a header, and a header included
by two translation units would warn about every helper it does not use, so the
helpers carry `NG_MAYBE_UNUSED` and the one check that would have caught this
class of bug is switched off by the same attribute that makes the layout
possible. The result is a function that sits in the source, compiles, is counted in
the binary, and answers no question - until the day someone "fixes" a bug in it.

Three answers, in the order they matter:

  dead        no call anywhere, not even from a test: delete it
  test-only   only a test calls it: that is a decision worth naming, because the
              app has no reason to keep the code and the test is the only thing
              that would notice if it went
  live        something in src/ calls it

Definitions are found textually, not by parsing C: this is a pointer at a list of
names to read, not a proof. A function reached through a function pointer, or by
name from a string, is reported dead here and is not - so the output is a question
asked, not a verdict handed down.
"""
import os
import re
import sys
from collections import Counter

SRC_DIRS = ["src", "libs/engine", "libs/data", "libs/ui"]
TEST_DIRS = ["test"]

DECL_RE = re.compile(r"(?m)^(?:NG_MAYBE_UNUSED\s+)?static\s+"
                     r"[^{};]*\b(\w+)\s*\([^{};]*\)\s*;")

# A definition: `static` (optionally with NG_MAYBE_UNUSED / a return type before
# the name), the argument list, and then `{` - a prototype ends in `;` instead.
DEF_RE = re.compile(
    r"(?m)^(?:(?:NG_MAYBE_UNUSED|static|inline|const|unsigned|struct\s+\w+|"
    r"int|void|char|float|double|size_t|long|short)\s+)+"
    r"\**\s*(\w+)\s*\([^;{]*\)\s*\{")

# A definition whose opening brace is on a later line (long argument list).
DEF_OPEN_RE = re.compile(r"(?m)^(?:(?:NG_MAYBE_UNUSED|static|inline|const|unsigned|"
                         r"struct\s+\w+|int|void|char|float|double|size_t|long|short)\s+)+"
                         r"\**\s*(\w+)\s*\(")


def strip_comments(t):
    """`// ...` and `/* ... */` gone, string and character literals gone, newlines
    kept so the line numbers in the output still point at the source."""
    out = []
    i, n = 0, len(t)
    while i < n:
        c = t[i]
        if c == "/" and i + 1 < n and t[i + 1] == "/":
            while i < n and t[i] != "\n":
                i += 1
        elif c == "/" and i + 1 < n and t[i + 1] == "*":
            j = t.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append("".join(ch if ch == "\n" else " " for ch in t[i:j]))
            i = j
        elif c == '"' or c == "'":
            q, j = c, i + 1
            while j < n and t[j] != q:
                j += 2 if t[j] == "\\" else 1
            i = min(j + 1, n)
            out.append(" ")
        else:
            out.append(c)
            i += 1
    return "".join(out)


def files(dirs):
    for d in dirs:
        if not os.path.isdir(d):
            continue
        for name in sorted(os.listdir(d)):
            if name.endswith((".c", ".h")):
                yield os.path.join(d, name)


def definitions(path):
    """(name, line) for each function definition in this file."""
    text = open(path, encoding="utf-8", errors="replace").read()
    out = []
    for m in DEF_OPEN_RE.finditer(text):
        # the signature runs to the first `)` followed by `{` or `;`
        tail = text[m.end():m.end() + 4000]
        close = tail.find(")")
        if close < 0:
            continue
        after = tail[close + 1:close + 40]
        brace = after.find("{")
        semi = after.find(";")
        if brace < 0:
            continue
        if semi >= 0 and semi < brace:
            continue                      # a prototype, not a definition
        line = text[:m.start()].count("\n") + 1
        out.append((m.group(1), line))
    return out


def main():
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    os.chdir(here)

    src = list(files(SRC_DIRS))
    tests = list(files(TEST_DIRS))
    allfiles = src + tests
    raw = {p: open(p, encoding="utf-8", errors="replace").read() for p in allfiles}
    # A name written in a comment is not a name being used, and this program writes
    # about its own functions in comments constantly. So: comments and literals out
    # first, then count. A use is any mention at all - `ui_draw_grid` by itself is a
    # function pointer going into a node table, and counting only `name(` reported
    # 34 live callbacks as dead.
    code = {p: strip_comments(t) for p, t in raw.items()}

    # One tokenising pass per file, not one regex scan per function: there are 525
    # functions and 30 files, and scanning every file for every name took eight
    # seconds, which is long enough that a check like this stops being run.
    words = {p: Counter(re.findall(r"[A-Za-z_]\w*", t)) for p, t in code.items()}
    # A forward declaration is not a use, and in this layout almost every helper has
    # one near the top of the file. It is recognised by starting at column zero with
    # `static` (or NG_MAYBE_UNUSED in front of it): anything indented is a
    # statement, and `return ui_open_into(...);` is a use that must not be
    # subtracted away.
    decl = {p: Counter(DECL_RE.findall(t)) for p, t in code.items()}

    rows = []
    for path in src:
        for (name, line) in definitions(path):
            used_src = sum(words[p][name] for p in src)
            used_test = sum(words[p][name] for p in tests)
            used_src -= 1                                # the definition itself
            used_src -= sum(decl[p][name] for p in src)  # the prototypes
            used_test -= sum(decl[p][name] for p in tests)
            if used_src <= 0 and used_test <= 0:
                rows.append(("dead", path, line, name, 0))
            elif used_src <= 0:
                rows.append(("test-only", path, line, name, used_test))

    dead = [r for r in rows if r[0] == "dead"]
    only = [r for r in rows if r[0] == "test-only"]

    print("%d functions defined in src/, %d of them called only by tests, "
          "%d called by nothing at all" %
          (sum(len(definitions(p)) for p in src), len(only), len(dead)))
    if dead:
        print("\ndead - no call in src/ and none in test/:")
        for _, p, l, n, _x in dead:
            print("  %-22s %5d  %s" % (p, l, n))
    if only:
        print("\ntest-only - the app does not call these; a test does:")
        for r in only:
            print("  %-22s %5d  %s  (%d test call%s)" %
                  (r[1], r[2], r[3], r[4], "" if r[4] == 1 else "s"))
    if dead:
        print("\nA dead function is not harmless: it is compiled, it is in the")
        print("binary, and the next person who reads it assumes something calls it.")
    return 1 if dead else 0


if __name__ == "__main__":
    sys.exit(main())
