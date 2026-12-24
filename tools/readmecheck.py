"""readmecheck.py -- the README and docs/GUIDE.md still describe the program.

They were one file until December 2026, and "the README" below means both.

The manual is checked from six directions.  The README was checked from one:
examplecheck.py runs the command lines it prints.  Everything else in it --
the table of commands, the list of options, the backends named beside `--gfx`
-- was prose nothing read, and prose nothing reads goes stale in the ordinary
way.  It had, in three separate ways, and none of them failed anything:

  * `kitty` was still offered as a backend, twice, long after it was measured
    drawing in none of the three supported terminals and removed.  A reader
    following the README asks for a backend that no longer exists.
  * six abbreviations were the ones the commands used to declare.  The README
    taught `:cm[ap]`, `:go[to]`, `:tern[ary]`, `:fi[t]`, `:nor[mal]`,
    `:mes[sages]`; the program had since shortened all six to a single
    letter or two.  A short form taught longer than it is teaches the reader
    to type more than they must, which is the opposite of having one.
  * ten of the fifty-five commands were named nowhere in the file at all --
    every one of the buffer commands, `:layers`, `:ls`, `:wq`, `:contour`,
    `:grid`, `:frame`, `:border` -- and `--version` with them.  The README's
    list read as complete and was four fifths of one.

Three things are deliberately not checked, and the reason is the same for
each: a rule that reported them would report correct text too.

The prose.  Whether a paragraph is still true is a question for a person, and
a checker that pretended to answer it would be the worse kind -- green about
something it never looked at.

A command written bare in the command table, `:swipe` where the program says
`:s[wipe]`.  That is a real omission, but the shape that would find it --
four spaces then a colon then a name -- is also the shape of every example
line in the file, `:syntax magnetic` and `:spread equal` among them, where
writing the name in full is exactly right.  Six false reports to catch one
omission is the trade this project has already refused elsewhere.

The keys.  They are a table in help.c and a table here, and comparing them
would want a parse of both; the manual is the place a reader is sent for the
complete list, and `:h keys` is checked.

So read the program.  The names, the abbreviations and the options come out
of `geotty --help commands` and `geotty --help options`, which is the text the manual
prints from the same table the viewer resolves against; the backends come out
of the `--gfx` line of the same output.  No list is kept here -- a list beside
the README would go stale in exactly the way the README did.

    python tools/readmecheck.py
    python tools/readmecheck.py --geotty build-gcc/geotty.exe
"""

import os
import re
import subprocess
import sys

# `:h[elp]` and `:wq` -- a command with its short form marked, or one already
# as short as it goes.  The same shape on both sides, so what is compared is
# the string a reader sees rather than a parse of it.
CMD = re.compile(r":([a-z][a-z0-9]*)(?:\[([a-z0-9]+)\])?")


def run(geotty, *args):
    # Absolute, because CreateProcess does not search for a relative path
    # written with forward slashes -- `--geotty dist/geotty.exe` is a path a shell
    # accepts and this did not, which reads as a missing build.
    p = subprocess.run([os.path.abspath(geotty)] + list(args),
                       capture_output=True)
    if p.returncode != 0:
        sys.stderr.write("readmecheck: %s %s exited %d\n"
                         % (geotty, " ".join(args), p.returncode))
        sys.exit(2)
    return p.stdout.decode("utf-8", "replace")


def spellings(text):
    """{name: the way the program writes it}, from the printed command list.

    The left column only.  The prose of that same topic writes `:h motion`
    and `:q`, which carry no bracket; taking those would record `help` as
    being spelled `:h` and then report the README's correct `:h[elp]` as
    wrong."""
    out = {}
    for line in text.splitlines():
        m = re.match(r"    :([a-z][a-z0-9]*)(\[([a-z0-9]+)\])?(\s|$)", line)
        if m:
            out[m.group(1) + (m.group(3) or "")] = m.group(0).strip()
    return out


def check_commands(readme, cmds, bad):
    """Every command spelled the way the program spells it, and none missing.

    A sentence naming a command bare -- "`:normal` is the exception" -- is
    English rather than a claim about the short form, so only a bracketed
    spelling is compared.  A bare name still counts as naming the command,
    which is what the second half asks about."""
    named = {}
    for m in CMD.finditer(readme):
        name = m.group(1) + (m.group(2) or "")
        named.setdefault(name, set()).add(m.group(0))

    for name in sorted(named):
        if name not in cmds:
            continue
        for written in sorted(named[name]):
            if "[" in written and written != cmds[name]:
                bad.append("  :%s is spelled %s here and %s by the program"
                           % (name, written, cmds[name]))

    for name in sorted(cmds):
        if name not in named:
            bad.append("  :%s exists and the README never names it" % name)


def check_options(readme, opts, bad):
    """Every option named, and nothing named that is not one.

    The second half reads only lines that start an option block entry -- four
    spaces and two dashes -- because the README quotes `gdal_translate -co`
    and `gdaladdo`, and a checker that reported those would be one people
    learn to run with their eyes shut."""
    written = set()
    for m in re.finditer(r"--([a-z][a-z0-9-]*)", readme):
        written.add("--" + m.group(1))
    declared = set(re.findall(r"^ {4}(--[a-z][a-z0-9-]*)", readme, re.M))

    for o in sorted(declared - opts):
        bad.append("  %s is offered as an option and is not one" % o)
    for o in sorted(opts - written):
        bad.append("  %s exists and the README never names it" % o)


def check_backends(readme, backends, bad):
    """Every backend the README offers is one the program has.

    Two shapes promise a list, and both are read.

    The first names the option and then its placeholder: `--gfx BACKEND
    sixel, iterm ... or ansi` in the options block, and `:gf[x] BACKEND ...`
    in the command table.  Both spellings are looked for -- the command
    table writes the short form, and a rule that only knew `gfx` read one of
    the two lines `kitty` was on.

    The second has no placeholder at all: `--gfx a|b|c`, the option followed
    straight by its alternatives.  That is where `kitty` was a third time,
    and this rule was written for the first shape only, so the audit that
    took it out of two places left it in the prose eight lines further down
    and reported no disagreements.  A reader who found that line asked for a
    backend that exits 2.

    Neither shape guesses.  A pipe-separated run of lowercase words directly
    after `--gfx` is a list of backends and cannot be anything else, which is
    the test this file applies before adding a rule."""
    for line in readme.splitlines():
        if "BACKEND" not in line:
            continue
        if "gfx" not in line and "gf[x]" not in line:
            continue
        tail = line.split("BACKEND", 1)[1]
        for word in re.split(r",| or ", tail):
            # The placeholder is written `BACKEND` in one line and `[BACKEND]`
            # in the other, so the closing bracket rides on the first name.
            word = word.strip(" \t`[].")
            if not word:
                continue
            if word not in backends:
                bad.append("  %s is offered as a backend and is not one: %s"
                           % (word, line.strip()))

    for line in readme.splitlines():
        for run in re.findall(r"--gfx ([a-z]+(?:\|[a-z]+)+)", line):
            for word in run.split("|"):
                if word not in backends:
                    bad.append("  %s is offered as a backend and is not one: "
                               "%s" % (word, line.strip()))


def main(argv):
    geotty = os.path.join("build", "geotty.exe")
    if "--geotty" in argv:
        geotty = argv[argv.index("--geotty") + 1]
    if not os.path.exists(geotty):
        sys.stderr.write("readmecheck: no %s -- build first, or pass --geotty\n"
                         % geotty)
        return 2

    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    # Two files, read as one.  The lists live in the guide and the README is
    # the front page, so "named somewhere a reader is sent" is the question,
    # and a wrong name in either is wrong.
    readme = "\n".join(open(os.path.join(root, f), encoding="utf-8",
                            errors="replace").read()
                       for f in ("README.md", os.path.join("docs", "GUIDE.md")))

    cmds = spellings(run(geotty, "--help", "commands"))
    opts_text = run(geotty, "--help", "options")
    opts = set(re.findall(r"^ {6}(--[a-z][a-z0-9-]*)", opts_text, re.M))

    # The backends off the program's own --gfx line, rather than off a list
    # kept here: "sixel, iterm, sextant, quadrant or ansi".
    backends = set()
    for line in opts_text.splitlines():
        if line.strip().startswith("--gfx ") and "BACKEND" in line:
            for word in re.split(r",| or ", line.split("BACKEND", 1)[1]):
                if word.strip():
                    backends.add(word.strip())
            break

    # A checker must be unable to be green about nothing.  Each number is
    # well under what the program has and well over what a broken parse
    # returns, and the message says which side failed to read.
    if len(cmds) < 40 or len(opts) < 15 or len(backends) < 4:
        print("readmecheck: read %d commands, %d options, %d backends from "
              "%s -- a broken parse, not a small program"
              % (len(cmds), len(opts), len(backends), geotty))
        return 2

    bad = []
    check_commands(readme, cmds, bad)
    check_options(readme, opts, bad)
    check_backends(readme, backends, bad)

    for b in bad:
        print(b)
    print("%s -- %d commands, %d options, %d backends; %d disagreements"
          % ("ok" if not bad else "FAILED",
             len(cmds), len(opts), len(backends), len(bad)))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
