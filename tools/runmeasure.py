"""Run lengths down a column of a photographed frame.

    python tools\\runmeasure.py SHOT.png [COLUMN]

Reduces a photograph of a terminal to the one number the grid arguments turn
on: how tall each sample is drawn, in screen pixels.  Fed a picture of
`mkraster --pattern stripes` -- one raster row on, one off -- every band of a
character cell differs from its neighbours, so a run of one colour down the
screen is a sample, and the run lengths are the sample heights the terminal
actually used.

    all runs one length      the grid is even at this zoom
    two lengths, one apart   nearest-neighbour alternation
    more than two            the cell's bands are uneven as well

Lengths are counted over every run, not over each colour separately.  A
picture whose light runs are all 7 and whose dark runs are all 13 is uniform
in each colour and has samples of two heights, which is the defect and not
the absence of it.

That distinction is the whole of `rv --help terminal`'s advice about zoom and
font size, and this is how the numbers in docs/TESTING.md were taken.  Rerun
it when a terminal or a font is updated: the tables there are measurements of
one machine on one day, not properties of the protocols.

Three things learned by getting it wrong, all of which look like results:

  * A centroid is not a landmark.  Measuring where four blocks meet by taking
    the centroid of the two light ones is exact while both are whole and
    meaningless once the window clips them, which zooming in does.  The tell
    was that the light area grew by a third where a root-two zoom doubles it.

  * The first edge along a row is rv's own outline.  Where the data stops is
    drawn as a one-pixel white line, so a scan looking for a colour change
    finds the raster's border before anything inside it.

  * A flat column is an answer.  At half a row per sample the stripe pattern
    is at the Nyquist limit and aliases to one colour: there is nothing to
    measure and that is correct, so this says so rather than reporting a
    number taken from noise.
"""
import struct
import sys
import zlib
from collections import Counter


def load(path):
    """Minimal PNG reader: enough for what shot.ps1 writes."""
    d = open(path, 'rb').read()
    i, idat, pal = 8, b'', None
    w = h = ct = None
    while i < len(d):
        ln = struct.unpack('>I', d[i:i + 4])[0]
        typ = d[i + 4:i + 8]
        data = d[i + 8:i + 8 + ln]
        if typ == b'IHDR':
            w, h, _bd, ct = struct.unpack('>IIBB', data[:10])
        elif typ == b'PLTE':
            pal = data
        elif typ == b'IDAT':
            idat += data
        i += 12 + ln
    raw = zlib.decompress(idat)
    nch = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ct]
    stride = w * nch
    rows, prev, p = [], bytearray(stride), 0
    for _ in range(h):
        f = raw[p]
        p += 1
        line = bytearray(raw[p:p + stride])
        p += stride
        for x in range(stride):
            a = line[x - nch] if x >= nch else 0
            b = prev[x]
            c = prev[x - nch] if x >= nch else 0
            if f == 1:
                line[x] = (line[x] + a) & 255
            elif f == 2:
                line[x] = (line[x] + b) & 255
            elif f == 3:
                line[x] = (line[x] + (a + b) // 2) & 255
            elif f == 4:
                pp = a + b - c
                pa, pb, pc = abs(pp - a), abs(pp - b), abs(pp - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[x] = (line[x] + pr) & 255
        rows.append(bytes(line))
        prev = line
    return w, h, ct, nch, pal, rows


def main(argv):
    if len(argv) < 2:
        print(__doc__.strip().splitlines()[2].strip())
        return 2
    w, h, ct, nch, pal, rows = load(argv[1])

    def lum(y, x):
        if ct == 3:
            v = rows[y][x]
            r, g, b = pal[v * 3], pal[v * 3 + 1], pal[v * 3 + 2]
        else:
            o = x * nch
            r, g, b = rows[y][o], rows[y][o + 1], rows[y][o + 2]
        return (r * 299 + g * 587 + b * 114) // 1000

    col = int(argv[2]) if len(argv) > 2 else w // 3
    # Below the title bar, above the status line: both are text, and text is
    # not what is being measured.
    top, bot = 60, h - 90
    vals = [lum(y, col) for y in range(top, bot)]
    lo, hi = min(vals), max(vals)
    if hi - lo < 40:
        print('column %d is flat (%d..%d) -- nothing to measure, which at '
              'half a row per sample is the right answer' % (col, lo, hi))
        return 1

    mid = (lo + hi) // 2
    runs, cur, n = [], vals[0] > mid, 1
    for v in vals[1:]:
        b = v > mid
        if b == cur:
            n += 1
        else:
            runs.append((cur, n))
            cur, n = b, 1
    runs.append((cur, n))
    # The first and last are cut off by where the window was sampled, so they
    # are not evidence about anything.
    runs = runs[1:-1]
    light = Counter(n for b, n in runs if b)
    dark = Counter(n for b, n in runs if not b)
    if not light or not dark:
        print('column %d has runs of one colour only' % col)
        return 1

    print('column %d, %d runs' % (col, len(runs)))
    print('  light %s' % sorted(light.items()))
    print('  dark  %s' % sorted(dark.items()))
    # Every run, not every run of each colour.  Counting the two colours
    # separately called sextant at 2:1 even, because its light runs were all
    # 7 and its dark runs all 13 -- perfectly uniform within each colour and
    # samples of two different heights, which is exactly the defect being
    # looked for.  A sample is a run whatever colour it came out.
    kinds = sorted(set(light) | set(dark))
    print('  %s' % ('even -- every run %d pixels' % kinds[0]
                    if len(kinds) == 1 else
                    'uneven -- runs of %s' %
                    ', '.join(str(k) for k in kinds)))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
