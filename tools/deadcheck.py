r"""deadcheck.py -- every exported function in src\ is called by something.

Static dead code needs no tool.  gcc says `defined but not used` and the
build is held at zero warnings, so a `static` function with no callers cannot
survive a commit.  A *non-static* one can survive for ever: it is declared in
a header, the linker keeps it because it is exported, and no compiler on
either toolchain has any reason to object.

`gty_proj_set_oblique` lived that way.  Twenty-six lines, a declaration in
proj.h with a paragraph explaining when to reach for it, and no caller
anywhere in the tree -- the oblique Mercators are built from a PROJ string
and from WKT, which set the fields directly.  It was found by reading, which
is not a method that scales, and it is the reason this exists.

What counts as a call
---------------------

A name used anywhere other than the .c that defines it and the .h that
declares it.  The tests count: a function the suite drives is a function with
a caller, and several here are exported for exactly that reason -- the whole
of the second list in app\internal.h is.

Comments do not count, and neither does prose.  Stripping them is the point:
`gty_proj_set_oblique` appeared in AGENTS.md, and a name that survives only in
a sentence about it is dead code with an obituary rather than a caller.  An
earlier version of this check counted that mention and reported the tree
clean, which is the failure mode this file is supposed to be immune to.

    python tools\deadcheck.py

Exit 0 when every exported function has a caller, 1 with a line each for the
ones that do not.
"""
import io
import os
import re
import subprocess
import sys

files = [f for f in subprocess.run(['git', 'ls-files'], capture_output=True,
                                   text=True).stdout.split('\n') if f.strip()]

cmt = re.compile(r'/\*.*?\*/', re.S)
body = {}
for f in files:
    if not f.endswith(('.c', '.h')):
        continue
    try:
        body[f] = cmt.sub('', io.open(f, encoding='utf-8',
                                      errors='replace').read())
    except OSError:
        pass

# A definition at column zero, not marked static, with the body's brace on
# this line or the next.  Deliberately strict: a shape this does not
# recognize is a function it does not check, which is a gap and not a false
# alarm, and the floor below is what stops the gap growing quietly.
defre = re.compile(r'^([A-Za-z_][\w]*[\w \t*]*?[*\s])([a-z_][a-z0-9_]*)'
                   r'\s*\([^;]*$')

seen = []
for f in sorted(body):
    if not f.startswith('src/') or not f.endswith('.c'):
        continue
    raw = io.open(f, encoding='utf-8', errors='replace').read().split('\n')
    for i, line in enumerate(raw, 1):
        if line[:1] in (' ', '\t', '}', '#', '/', '*', '') or \
           line.startswith('static'):
            continue
        m = defre.match(line)
        if not m:
            continue
        name = m.group(2)
        if name in ('if', 'for', 'while', 'switch', 'return', 'sizeof'):
            continue
        seen.append((f, i, name))

# A verdict from nothing is the thing to refuse.  The tree has had well over
# two hundred exported functions for as long as this has existed; a run that
# finds a handful has a broken pattern, not a tidy tree.
if len(seen) < 150:
    sys.exit('deadcheck: only %d exported functions found, which means the '
             'pattern is broken rather than the tree being small' % len(seen))

dead = []
for f, i, name in seen:
    pat = re.compile(r'\b' + re.escape(name) + r'\b')
    callers = 0
    for g, t in body.items():
        if g == f:
            continue
        n = len(pat.findall(t))
        if not n:
            continue
        # A header that names it once is declaring it, not calling it.
        if g.endswith('.h') and n == 1:
            continue
        callers += n
    # Its own file may call it too -- that is a caller, but it also means the
    # name need not be exported at all, which is a different finding and not
    # this one's.  So the test is that the name occurs in its own file
    # exactly once: as the definition, and never again.  `<= 2` was the first
    # attempt and reported two of the platform layer's own event functions,
    # each of which is defined once and called once in the same file.
    if callers == 0 and len(pat.findall(body[f])) < 2:
        dead.append((f, i, name))

for f, i, name in dead:
    print('   %s is exported from %s:%d and called from nowhere'
          % (name, f, i))
print('%d exported functions, %d with no caller' % (len(seen), len(dead)))
sys.exit(1 if dead else 0)
