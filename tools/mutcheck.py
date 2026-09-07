r"""mutcheck.py -- every mutation still matches the code it means to break.

mutate.py is run by hand, so a mutation can go stale against code that no
longer exists and report "0 mutations nothing noticed" -- a verdict from
nothing.  That happened to split.py and outline.py, and when this check was
first written it found nine more files the same way: twelve mutations naming
code that had been renamed out from under them, and one whose `old` had come
to match five places, which mutate.py refuses to apply.

So this holds the two properties staleness breaks, without building anything:

  - every file in tools\mutations names a SOURCE that exists
  - every mutation's `old` appears in that source exactly once

Exactly once is mutate.py's own precondition: zero means the code moved, and
two or more means the mutation could silently land on the wrong line.  A
mutation that fails here has not been run against the suite since the code
changed, whatever its last run said.

    python tools\mutcheck.py

Exit status 0 when every mutation matches, 1 with a line per failure.
"""
import glob
import io
import os
import sys

files = sorted(glob.glob(os.path.join('tools', 'mutations', '*.py')))
if not files:
    # Nothing found is not everything passing: an empty directory would let
    # this print success for ever while the suite went unverified.
    sys.exit('no mutation files under tools\\mutations -- the glob is '
             'broken, not the mutations')

bad = 0
total = 0
for mf in files:
    ns = {}
    exec(io.open(mf, encoding='utf-8').read(), ns)
    name = os.path.basename(mf)
    src = ns.get('SOURCE')
    if not src:
        print('  %-14s names no SOURCE' % name)
        bad += 1
        continue
    if not os.path.exists(src):
        print('  %-14s names %s, which does not exist' % (name, src))
        bad += 1
        continue
    text = io.open(src, encoding='utf-8').read()
    for m in ns['MUTATIONS']:
        total += 1
        n = text.count(m[1])
        if n != 1:
            print('  %-14s %-48s %s' %
                  (name, m[0][:48],
                   'matches nothing in ' + src if n == 0
                   else 'matches %d places in %s' % (n, src)))
            bad += 1

if bad:
    sys.exit('%d stale -- run mutate.py on each repaired file: a mutation '
             'is only evidence once the suite has caught it again' % bad)
print('ok -- %d mutations in %d files, every one matches its source'
      % (total, len(files)))
