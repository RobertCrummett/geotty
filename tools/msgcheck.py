"""msgcheck.py -- every status message fits the window it will be read in.

The status line clips from the right, and these messages are written so the
remedy is at the end: "unknown colormap: nosuch -- try gray, viridis, ...".
So a message too long for the window loses precisely the half worth having,
and keeps the half that only says something is wrong.

matrix.ps1 already measures this, but only for messages that happen to be
emitted while it runs -- it reads them out of the log.  A message behind a
condition no test creates is never emitted, never logged, and never measured:
the one that prompted this ran to 106 columns and only appeared with a tile
cache too small to hold the view, which nothing exercises.  It was found by
photographing it, cut at "-- a l".

So read the source instead, and measure every message whether or not anything
triggers it.  What is measured is the literal text, with the format specifiers
left as they are: an expansion can only make a line longer, so a literal over
the limit is certainly over it, and this can report no message that is
actually fine.

    python tools/msgcheck.py
    python tools/msgcheck.py --limit 78
"""

import io
import os
import re
import sys

# Eighty is the width to survive; two columns are left for the clip marker.
LIMIT = 78

# status(a, "..." "..." , args) -- the literals, wherever they are broken.
BS = chr(92)
CALL = re.compile(r"\bstatus\s*\(\s*a\s*,\s*(.*?)\)\s*;", re.S)
LIT = re.compile(chr(34) + "((?:[^" + chr(34) + BS + BS + "]|" + BS + BS + ".)*)" + chr(34))


def first_argument(chunk):
    """Just the format string, stopping at the comma that ends it.

    Without this the literals of every later argument are glued onto the end
    of the format, and a call whose arguments are ternaries reports the two
    branches run together -- "%d %s is openare open" -- as an over-long
    message.  It reported five of those before this existed, which would have
    made the check something to argue with rather than something to trust.
    """
    depth, i, in_str = 0, 0, False
    while i < len(chunk):
        c = chunk[i]
        if in_str:
            if c == BS:
                i += 2
                continue
            if c == chr(34):
                in_str = False
        elif c == chr(34):
            in_str = True
        elif c in "([":
            depth += 1
        elif c in ")]":
            depth -= 1
        elif c == "," and depth == 0:
            return chunk[:i]
        i += 1
    return chunk


def alternatives(arg):
    """The format argument split at a ternary, since each branch is a message.

    status(a, cond ? "one thing" : "another") is two messages sharing a call,
    and measuring their literals together reports a length neither of them
    has.  "the two datasetsno swipe line" was the join that gave it away.
    """
    parts, depth, start, i, in_str = [], 0, 0, 0, False
    while i < len(arg):
        c = arg[i]
        if in_str:
            if c == BS:
                i += 2
                continue
            if c == chr(34):
                in_str = False
        elif c == chr(34):
            in_str = True
        elif c in "([":
            depth += 1
        elif c in ")]":
            depth -= 1
        elif c in "?:" and depth == 0:
            parts.append(arg[start:i])
            start = i + 1
        i += 1
    parts.append(arg[start:])
    return [p for p in parts if chr(34) in p]


def literal_text(chunk):
    """The concatenated literal part of one call's arguments."""
    out = []
    for m in LIT.finditer(chunk):
        s = m.group(1)
        s = s.replace(chr(92) + '"', '"')
        s = s.replace(chr(92) + chr(92), chr(92))
        out.append(s)
    return "".join(out)


def main(argv):
    limit = LIMIT
    if "--limit" in argv:
        limit = int(argv[argv.index("--limit") + 1])

    files = []
    for root, _dirs, names in os.walk("src"):
        for n in names:
            if n.endswith(".c"):
                files.append(os.path.join(root, n))

    total = 0
    bad = []
    for path in sorted(files):
        with io.open(path, encoding="utf-8", newline="") as f:
            src = f.read()
        for m in CALL.finditer(src):
            for alt in alternatives(first_argument(m.group(1))):
                text = literal_text(alt)
                if not text:
                    continue
                total += 1
                # An embedded newline means it is not a status line.
                if chr(92) + "n" in text:
                    continue
                if len(text) > limit:
                    line = src.count(chr(10), 0, m.start()) + 1
                    bad.append((path, line, len(text), text))

    if total == 0:
        sys.stderr.write("msgcheck: found no status messages at all -- the "
                         "pattern is wrong, not the messages\n")
        return 2

    for path, line, n, text in bad:
        print("  %s:%d is %d columns" % (path.replace(os.sep, "/"), line, n))
        print("      %s" % text)

    print("%s -- %d status messages, %d over %d columns"
          % ("ok" if not bad else "FAILED", total, len(bad), limit))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
