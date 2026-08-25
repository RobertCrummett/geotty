"""examplecheck.py -- run every `rv ...` line the manual prints.

The manual is full of command lines, and a command line in a manual is the
first thing anybody copies.  One that no longer works is worse than no example
at all: it does not merely fail to help, it costs the reader the time to work
out whether they mistyped it.

So run them.  The examples are extracted from `rv --help all`, which is the
same text the panels show, so this checks what a reader actually sees rather
than a list kept somewhere alongside it.

    python tools/examplecheck.py
    python tools/examplecheck.py --rv build-gcc/rv.exe

Lines that are notation rather than commands are skipped and counted: `...`
stands for "and the rest", `<CR>` for a keystroke, `[options]` for the shape
of the command line.  Everything else has to run.  A few examples are meant to
fail -- the manual uses them to show what a refusal looks like -- and are
recognised by the deliberately invalid name they contain.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

rv = os.path.normpath("build/rv.exe")
argv = sys.argv[1:]
if argv[:1] == ["--rv"]:
    rv = os.path.normpath(argv[1])

if not os.path.exists(rv):
    sys.exit("%s not built -- run .\\build.ps1 first" % rv)

DATA = {
    "survey.rvr": "data/survey.rvr",
    "survey.tif": "data/survey.rvr",     # the examples are about options
    "rtp.tif":    "data/survey.rvr",     # not about the container
    "2019.tif":   "data/survey.rvr",
    "2024.tif":   "data/small.rvr",
}
for want in ("data/survey.rvr", "data/small.rvr"):
    if not os.path.exists(want):
        sys.exit("%s not found -- run tools\\mkdata.ps1 first" % want)

out = subprocess.run([rv, "--help", "all"], capture_output=True, text=True)
if out.returncode != 0:
    sys.exit("rv --help all exited %d" % out.returncode)

tmp = tempfile.mkdtemp(prefix="rvexample")
ran = skipped = bad = 0
try:
    for line in out.stdout.splitlines():
        s = line.strip()
        if not s.startswith("rv ") and s != "rv":
            continue
        # The manual sets a trailing comment two or more spaces away.
        s = re.split(r"\s{2,}", s)[0].strip()
        if "..." in s or "<CR>" in s or "[options]" in s:
            skipped += 1
            continue

        # A shell-ish split that keeps quoted arguments whole.
        args = [a.strip('"') for a in re.findall(r'"[^"]*"|\S+', s)][1:]
        args = [DATA.get(a, a) for a in args]
        # Anything written is written where it can be thrown away.
        args = [os.path.join(tmp, a) if a.endswith(".png") else a
                for a in args]

        # An example with no --print, --render, --help or --version is asking
        # for a session, and there is no terminal here.  It is still worth
        # running: it has to get all the way to wanting one, which is what
        # says every option in it parsed and every file in it opened.
        needs_terminal = not any(
            a in ("--print", "--render", "--help", "--version") for a in args)
        want_fail = any("nosuch" in a for a in args)

        shown = " ".join(('"%s"' % a) if " " in a else a for a in args)
        r = subprocess.run([rv] + args, capture_output=True, text=True)
        said = (r.stderr or r.stdout).strip()
        ran += 1

        if want_fail:
            # A deliberate failure is refused before anything else, including
            # before it can want a terminal.
            ok = r.returncode != 0
            note = "  (refused, as the manual says it is)"
        elif needs_terminal:
            ok = r.returncode != 0 and "is not a terminal" in said
            note = "  (wanted a terminal, which is as far as it can get here)"
        else:
            ok = r.returncode == 0
            note = ""

        if ok:
            print("  ok    rv %s%s" % (shown, note))
        else:
            bad += 1
            print("  FAIL  rv %s" % shown)
            print("        exit %d: %s" % (r.returncode, said[:160]))
finally:
    shutil.rmtree(tmp, ignore_errors=True)

print("")
if bad:
    sys.exit("%d of %d examples do not work (%d skipped as notation)"
             % (bad, ran, skipped))
print("ok -- all %d examples in the manual run (%d skipped as notation)"
      % (ran, skipped))
