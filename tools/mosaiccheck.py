"""Every mosaic glyph, read out of the C and checked against Unicode itself.

    python tools\\mosaiccheck.py

The text backends turn a bit pattern into a character, and there is no way to
look at the result without a terminal and a person.  But the *names* Unicode
gives these characters say exactly which subpixels they fill, so the mapping
can be checked against the standard:

    U+1FB14  BLOCK SEXTANT-235   ->  subpixels 2, 3 and 5 filled
    U+259E   QUADRANT UPPER RIGHT AND LOWER LEFT

Two things make this a check rather than a restatement.

The tables are read out of `src/terminal/gfx_text.c` rather than copied here.
A copy is a second statement of the same rule, and a second statement agrees
with the first however wrong the first is -- which is exactly what happened
inside test_interaction.c, where a helper re-derived the mapping the way the
encoder did and the two agreed while the display was wrong.

And `unicodedata` is the Unicode database shipped with Python, not our reading
of it.  So the two sides of the comparison have no common ancestor.

Bit k of a pattern is the k'th subpixel in reading order, so bit k is Unicode's
subpixel k+1:

        bit0 bit1          sextant 1  2
        bit2 bit3                  3  4
        bit4 bit5                  5  6

Exit 1 if any glyph fills the wrong subpixels, or if the source stops looking
the way this expects -- a mapping that cannot be read is not a mapping that
has been checked.
"""
import io
import re
import sys
import unicodedata

SRC = 'src/terminal/gfx_text.c'

# Shapes that predate the mosaic blocks and are named for what they are rather
# than for which subpixels they fill.  Filled in per grid, since "left half" is
# three subpixels of six and two of four.
def halves(w, h):
    n = w * h
    cell = lambda x, y: y * w + x + 1
    return {
        'SPACE':            set(),
        'FULL BLOCK':       set(range(1, n + 1)),
        'LEFT HALF BLOCK':  {cell(0, y) for y in range(h)},
        'RIGHT HALF BLOCK': {cell(w - 1, y) for y in range(h)},
        'UPPER HALF BLOCK': {cell(x, 0) for x in range(w)},
        'LOWER HALF BLOCK': {cell(x, h - 1) for x in range(w)},
    }


def source():
    return io.open(SRC, encoding='utf-8', newline='').read()


def read_quadrants(t):
    """The cp[16] table in build_quadrants, in order."""
    m = re.search(r'build_quadrants.*?static const unsigned cp\[16\] = \{'
                  r'(.*?)\};', t, re.S)
    if not m:
        raise SystemExit('cannot find the quadrant table in %s' % SRC)
    vals = re.findall(r'0x([0-9a-fA-F]+)\s*,', m.group(1))
    if len(vals) != 16:
        raise SystemExit('the quadrant table has %d entries, not 16'
                         % len(vals))
    return [int(v, 16) for v in vals]


def read_sextants(t):
    """The base codepoint, the two named gaps, and the special cases."""
    m = re.search(r'build_sextants.*?unsigned cp = 0x([0-9a-fA-F]+);', t, re.S)
    if not m:
        raise SystemExit('cannot find the sextant base codepoint in %s' % SRC)
    base = int(m.group(1), 16)

    body = re.search(r'build_sextants\b.*?\n\}', t, re.S).group(0)
    special = {}
    for cond, cp in re.findall(
            r'v == (\w+)\)\s*(?:c = )?0x([0-9a-fA-F]+)', body):
        if cond.isdigit():
            v = int(cond)
        else:
            d = re.search(r'#define\s+%s\s+(\d+)' % re.escape(cond), t)
            if not d:
                raise SystemExit('cannot resolve %s' % cond)
            v = int(d.group(1))
        special[v] = int(cp, 16)
    if len(special) != 4:
        raise SystemExit('expected four special patterns, read %d: %s'
                         % (len(special), sorted(special)))

    out, cp = {}, base
    for v in range(64):
        if v in special:
            out[v] = special[v]
        else:
            out[v] = cp
            cp += 1
    return out


def bits(v, n):
    return {k + 1 for k in range(n) if v >> k & 1}


def filled(cp, w, h):
    """Which subpixels Unicode says this character fills, or None."""
    try:
        nm = unicodedata.name(chr(cp))
    except ValueError:
        return None, None
    known = halves(w, h)
    if nm in known:
        return known[nm], nm
    m = re.fullmatch(r'BLOCK SEXTANT-(\d+)', nm)
    if m:
        return {int(c) for c in m.group(1)}, nm
    m = re.fullmatch(r'QUADRANT ((?:UPPER|LOWER) (?:LEFT|RIGHT)'
                     r'(?: AND (?:UPPER|LOWER) (?:LEFT|RIGHT))*)', nm)
    if m:
        pos = {('UPPER', 'LEFT'): 1, ('UPPER', 'RIGHT'): 2,
               ('LOWER', 'LEFT'): 3, ('LOWER', 'RIGHT'): 4}
        return {pos[(a, b)] for a, b in
                re.findall(r'(UPPER|LOWER) (LEFT|RIGHT)', m.group(1))}, nm
    return None, nm


def check(name, table, w, h):
    bad = 0
    for v, cp in sorted(table.items()) if isinstance(table, dict) \
            else enumerate(table):
        want = bits(v, w * h)
        got, nm = filled(cp, w, h)
        shape = ''.join('#' if v >> k & 1 else '.' for k in range(w * h))
        if got is None:
            print('  %-8s pattern %2d (%s) -> U+%04X %s'
                  % (name, v, shape, cp, nm or 'is not a character here'))
            bad += 1
        elif got != want:
            print('  %-8s pattern %2d (%s) -> U+%04X %s, which fills %s'
                  % (name, v, shape, cp, nm, sorted(got)))
            bad += 1
    print('%-8s %d patterns read from %s, checked against Unicode, %d wrong'
          % (name + ':', w * h and (1 << (w * h)), SRC, bad))
    return bad


t = source()
bad = check('sextant', read_sextants(t), 2, 3)
bad += check('quadrant', read_quadrants(t), 2, 2)

if bad:
    print('FAILED -- %d glyphs fill the wrong subpixels' % bad)
    sys.exit(1)
print('ok -- every mosaic glyph fills exactly the subpixels its pattern asks '
      'for, according to Unicode itself')
