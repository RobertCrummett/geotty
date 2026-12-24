"""Every word the manual answers to that it does not itself use.

help.c carries a table of words a reader arrives with -- "dummy" for a null
sample, "datum" for a coordinate system -- and the word this manual uses
instead.  The table is allowed to grow.  What makes growing it safe is this,
because a row goes wrong in two ways and neither says anything:

  * the target stops being in the manual, and the row points at nothing;

  * the typed word *starts* being in it.  Somebody adds a `:mask` command,
    or a topic that discusses masking, and now the row sends a reader who
    typed the right word away from the thing they wanted.  Nothing in the
    program notices: the search finds the real content first and the row is
    quietly never consulted, so it sits there being wrong until the day the
    content moves and it starts being consulted again.

Asked of the program rather than of a copy of its matching rules.  `geotty
--help WORD` prints one of three things and which one it is answers both
questions at once:

    "mask" is not a word this manual uses -- "nodata" is, in 9 topics
        the row is doing its job

    "mask" is in 3 topics
        the manual now uses the word.  The row is redundant at best and a
        redirection at worst -- take it out, or rename what took the word

    no help for mask
        the target is not in the manual either.  The row points nowhere

Run from the repository root, after a build.
"""
import os
import re
import subprocess
import sys

GEOTTY = os.path.join("build", "geotty.exe")
HELP = os.path.join("src", "app", "help.c")


def rows():
    """The SYNONYM table, as (typed, means) pairs."""
    src = open(HELP, encoding="utf-8").read()
    i = src.index("static const struct { const char *typed, *means; } SYNONYM[]")
    j = src.index("};", i)
    body = src[i:j]
    return re.findall(r'\{\s*"([^"]+)"\s*,\s*"([^"]+)"\s*\}', body)


def helped(word):
    """What `geotty --help word` says, as one line."""
    r = subprocess.run([GEOTTY, "--help", word], capture_output=True, text=True,
                       encoding="utf-8", errors="replace")
    return (r.stdout + r.stderr).strip().splitlines()[0].strip() if (
        r.stdout or r.stderr) else ""


def main():
    if not os.path.exists(GEOTTY):
        print("no %s -- run .\\build.ps1 first" % GEOTTY)
        return 2

    table = rows()
    if len(table) < 5:
        print("   only %d rows parsed out of help.c -- the table moved"
              % len(table))
        return 1

    bad, seen = 0, {}
    for typed, means in table:
        if typed in seen:
            print("   %s is in the table twice" % typed)
            bad += 1
        seen[typed] = means

        said = helped(typed)
        if "no help for" in said:
            print("   %s -> %s: neither is in the manual" % (typed, means))
            bad += 1
        elif "is not a word this manual uses" not in said:
            print("   %s: the manual uses this word now -- %s" % (typed, said))
            print("      the row sending it to %s is redundant at best and a"
                  % means)
            print("      redirection at worst.  Remove it, or rename what")
            print("      took the word")
            bad += 1
        elif ('"%s"' % means) not in said:
            print("   %s -> %s: answered with something else -- %s"
                  % (typed, means, said))
            bad += 1

        if "no help for" in helped(means):
            print("   %s -> %s: the target is not in the manual" % (typed, means))
            bad += 1

    print("%d words a reader may arrive with, %d wrong" % (len(table), bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
