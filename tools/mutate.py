"""Break each thing a suite names, and check that it says so.

A test is unverified until it has failed.  Every mutation here is a plausible
version of the code that is wrong in one way; the run reports whether the
suite noticed.

    python tools\\mutate.py tools\\mutations\\geotiff.py

A mutation file is plain Python assigning SOURCE to the file it mutates --
the pairing lives in the file so mutcheck.py can hold it to the source,
which a pairing given on a command line never was -- and MUTATIONS to a
list of

    (name, old, new)                 -- the suite is expected to catch this
    (name, old, new, why_it_survives) -- it is expected not to, and this says
                                        why, so a run of the file does not
                                        report the same two false gaps for
                                        ever

`old` must appear exactly once in the source, which is the check that stops a
mutation quietly matching the wrong line -- or matching a line that already
says what the mutation says, which proves nothing in either direction.  The
source is restored afterwards, including on an interrupt.

The verdict comes from the failure count in the summary line, not from
matching group names: the first version of this matched `FAIL (\\S+):`, which
does not match a group whose name has a space in it, so it reported ten
uncaught mutations in a suite that had already caught one of them.  A tool
that can produce a verdict from nothing is worth less than no tool.
"""
import io
import os
import re
import subprocess
import sys

# One argument, not two: the mutation file names its own source in SOURCE,
# because a pairing that lives only in the command line is a pairing nobody
# checks.  Two of these files sat stale against renamed code and reported
# "0 mutations nothing noticed" -- a verdict from nothing -- before the
# pairing was written down where mutcheck.py can hold it to the source.
if len(sys.argv) != 2:
    raise SystemExit('usage: python tools\\mutate.py tools\\mutations\\FILE.py'
                     '\n(the mutation file names its own source in SOURCE)')
ns = {}
exec(io.open(sys.argv[1], encoding='utf-8').read(), ns)
MUTATIONS = ns['MUTATIONS']
SRC = os.path.normpath(ns['SOURCE'])

TESTS = os.path.abspath(os.path.join('build', 'tests.exe'))


def build_and_run():
    b = subprocess.run(['powershell', '-NoProfile', '-File', 'build.ps1'],
                       capture_output=True, text=True, encoding='utf-8',
                       errors='replace')
    if 'ok -> build/' not in (b.stdout or ''):
        return None, ((b.stdout or '') + (b.stderr or ''))[-300:]
    t = subprocess.run([TESTS], capture_output=True, text=True,
                       encoding='utf-8', errors='replace')
    m = re.search(r'(\d+) checks, (\d+) failures', t.stdout or '')
    if not m:
        # No summary means the run died before the end.  A crash is a catch,
        # and a loud one, but it is not the same thing as a failed check.
        return 'crash (exit %d)' % t.returncode, None
    # The failing lines as well as the count.  Only the baseline reads them,
    # and only when it is about to refuse to run -- but "1 failures before
    # any mutation" with nothing else said is a dead end, and a suite of a
    # quarter of a million checks is not something to bisect by hand.
    return int(m.group(2)), '\n'.join(
        l for l in (t.stdout or '').splitlines() if 'FAIL' in l)[:600]


def main():
    orig = io.open(SRC, encoding='utf-8', newline='').read()
    base, why = build_and_run()
    if base is None:
        raise SystemExit('the tree does not build clean: %s' % why)
    if base != 0:
        raise SystemExit('%s failures before any mutation:\n%s' % (base, why))
    print('baseline: 0 failures')
    gaps = 0
    try:
        for m in MUTATIONS:
            name, old, new = m[0], m[1], m[2]
            expected = m[3] if len(m) > 3 else None

            if orig.count(old) != 1:
                print('%-48s SKIP -- %d matches' % (name, orig.count(old)))
                continue
            io.open(SRC, 'w', encoding='utf-8', newline='').write(
                orig.replace(old, new, 1))
            fails, why = build_and_run()
            if fails is None:
                print('%-48s did not build: %s' % (name, why))
            elif isinstance(fails, str):
                print('%-48s caught -- %s' % (name, fails))
            elif fails:
                print('%-48s caught -- %d failures' % (name, fails))
            elif expected:
                print('%-48s survives, as it should:\n%s%s'
                      % (name, ' ' * 4, expected))
            else:
                print('%-48s NOT CAUGHT' % name)
                gaps += 1
            sys.stdout.flush()
    finally:
        io.open(SRC, 'w', encoding='utf-8', newline='').write(orig)
        # And rebuild, which is not fussiness.  Restoring the source leaves
        # build/ holding the last mutant, and a mutant binary looks exactly
        # like a working one: the run after this one spent twenty minutes on
        # a bug in :line that was the last mutation in the list, still
        # linked.  A tool that leaves a wrong answer lying about where the
        # right one goes is worse than one that leaves nothing.
        again, why = build_and_run()
        if again == 0:
            print('restored, and rebuilt from the restored source')
        else:
            print('restored, but the rebuild is NOT clean -- build/ may still '
                  'hold a mutant: %s' % (why or again))
    print('%d mutation%s nothing noticed' % (gaps, '' if gaps == 1 else 's'))


main()
