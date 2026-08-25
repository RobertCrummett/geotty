"""Break each thing a suite names, and check that it says so.

A test is unverified until it has failed.  Every mutation is a plausible
version of the code that is wrong in one way; the run reports whether the
suite noticed.

The verdict comes from the failure count in the summary line, not from
matching group names: the first version of this matched `FAIL (\\S+):`, which
does not match a group whose name has a space in it, so it reported six
uncaught mutations in a suite that had caught one of them.  A tool that can
produce a verdict from nothing is worth less than no tool.

usage: mutate.py SRCFILE MUTATIONS.py
where MUTATIONS.py assigns a list of (name, old, new) triples to MUTATIONS.
"""
import io
import os
import re
import subprocess
import sys

SRC = sys.argv[1]
ns = {}
exec(io.open(sys.argv[2], encoding='utf-8').read(), ns)
MUTATIONS = ns['MUTATIONS']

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
        # No summary means the run died before the end -- a crash is a catch,
        # and a loud one, but it is not the same thing as a failed check.
        return 'crash (exit %d)' % t.returncode, None
    return int(m.group(2)), None


def main():
    orig = io.open(SRC, encoding='utf-8', newline='').read()
    base, why = build_and_run()
    if base is None:
        raise SystemExit('the tree does not build clean: %s' % why)
    if base != 0:
        raise SystemExit('%d failures before any mutation' % base)
    print('baseline: 0 failures')
    try:
        for name, old, new in MUTATIONS:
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
            else:
                print('%-48s NOT CAUGHT' % name)
            sys.stdout.flush()
    finally:
        io.open(SRC, 'w', encoding='utf-8', newline='').write(orig)
        print('restored')


main()
