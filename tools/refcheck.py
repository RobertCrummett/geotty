"""refcheck.py -- every `:h TOPIC` the manual points at must be a topic.

A cross-reference that goes nowhere is worse than no cross-reference.  The
reader is told where the answer is, goes there, and is told there is no such
topic -- so they conclude the manual is stale and stop trusting the rest of
it, which is a large price for one wrong word.

They appear the ordinary way: a topic is renamed, or a topic is referred to
before it is written.  Neither shows up as a failure anywhere, because
nothing in the program reads its own manual.

So read it.  The references come out of `geotty --help all`, which is the same
text the panels show, and each one is put back to `geotty --help TOPIC` to see
whether it answers.  No list is kept beside the manual: a list would go stale
in exactly the way this is meant to catch.

It checks the files the manual names as well -- "see docs/TERMINALS.md" is
the same promise, made about something that can be renamed without the
manual noticing.

    python tools/refcheck.py
    python tools/refcheck.py --geotty build-gcc/geotty.exe
"""

import os
import re
import subprocess
import sys

# What separates a reference from a word.
#
# A reference stands alone: it ends the sentence, or is closed by a bracket,
# or sits in a table column with a gap after it.  Prose does not -- "`:h`
# opens it" in the key table is the manual naming the key and carrying on in
# English, and a checker that reports that as a broken link is a checker
# people learn to ignore.
#
# The single space is the whole distinction, so it is worth saying why the
# rule is that and not something tidier.  Requiring punctuation alone was
# tried and dropped two real references -- ":h keys       every key" and its
# neighbor -- which is the worse failure: a checker that misses what it was
# written to find, while reporting that all is well.
REF = re.compile(r":h(?:elp)?\s+([a-z][a-z0-9-]*)"
                 r"(?=\s*[).,;:]|\s*$|\s{2,})", re.M)

# The manual also sends a reader out of the program: "measured in
# docs/TERMINALS.md".  That is the same promise as a `:h` reference and rots
# the same way -- a file renamed or moved, and nothing anywhere notices,
# because nothing in the program reads its own manual.  Cheap to check, so
# check it.
DOC = re.compile(r"\b(docs/[A-Za-z0-9_-]+\.md)\b")


def main(argv):
    geotty = os.path.join("build", "geotty.exe")
    if "--geotty" in argv:
        geotty = argv[argv.index("--geotty") + 1]
    if not os.path.exists(geotty):
        sys.stderr.write("refcheck: no %s -- build first, or pass --geotty\n" % geotty)
        return 2

    all_text = subprocess.run([geotty, "--help", "all"],
                              capture_output=True, text=True)
    if all_text.returncode != 0:
        sys.stderr.write("refcheck: %s --help all failed\n" % geotty)
        return 2
    text = all_text.stdout

    # Where each reference was written, so a bad one can be found and fixed
    # rather than merely reported.
    where = {}
    for line in text.splitlines():
        for m in REF.finditer(line):
            where.setdefault(m.group(1), line.strip())

    if not where:
        sys.stderr.write("refcheck: found no :h references at all, which "
                         "means the pattern is wrong, not the manual\n")
        return 2

    bad = []
    for topic in sorted(where):
        r = subprocess.run([geotty, "--help", topic], capture_output=True,
                           text=True)
        said = (r.stdout or "") + (r.stderr or "")
        if r.returncode != 0 or "no help for" in said:
            bad.append(topic)

    for topic in bad:
        print("  :h %s goes nowhere" % topic)
        print("      written as: %s" % where[topic])

    # And the files the manual points at outside itself.
    docs = {}
    for line in text.splitlines():
        for m in DOC.finditer(line):
            docs.setdefault(m.group(1), line.strip())
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    missing = [d for d in sorted(docs)
               if not os.path.exists(os.path.join(root, d))]
    for d in missing:
        print("  %s does not exist" % d)
        print("      written as: %s" % docs[d])

    n = len(where) + len(docs)
    print("%s -- %d references (%d :h, %d files), %d resolve"
          % ("ok" if not bad and not missing else "FAILED",
             n, len(where), len(docs), n - len(bad) - len(missing)))
    return 1 if bad or missing else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
