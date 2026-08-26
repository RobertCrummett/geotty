"""Run lengths down a column of a photographed frame.

    python tools\\runmeasure.py SHOT.png [LINE] [--across] [--bottom N]

Reduces a photograph of a terminal to the one number the grid arguments turn
on: how big each sample is drawn, in screen pixels.  Fed a picture of
`mkraster --pattern stripes` -- one raster row on, one off -- every band of a
character cell differs from its neighbours, so a run of one colour down the
screen is a sample, and the run lengths are the sample heights the terminal
actually used.

With --across it walks a row instead of a column, for a picture of
`--pattern vstripes`.  That is the axis the complaint named first -- "shifted
up and over" -- and the one nothing had measured in a picture: a cell nine
pixels wide splits 5/4 for a sextant, a fifth, larger than any of the errors
down the screen.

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

    across = '--across' in argv[2:]
    bottom = 90
    if '--bottom' in argv:
        bottom = int(argv[argv.index('--bottom') + 1])
    rest = [a for a in argv[2:] if not a.startswith('--')]
    if '--bottom' in argv:
        rest = [a for a in rest if a != argv[argv.index('--bottom') + 1]]
    if across:
        # A row through the middle of the picture, clear of the title bar and
        # the status line -- and clear of rv's own edge.
        #
        # Where the data stops is drawn as a white line one subpixel wide.
        # Down a column that line is the first and last run and gets dropped
        # with them; across a row it sits inside the scan and reads as a
        # sample a fifth the size of its neighbours, which is exactly the
        # defect being looked for.  It produced runs of "5, 15" on a cell
        # whose columns are in fact even.
        #
        # So the scan is trimmed into the interior: find where the picture
        # stops being the terminal's background and come in a twentieth of
        # its width, which is several subpixels at any cell this can
        # photograph and a small part of the run count.
        line = int(rest[0]) if rest else h // 2
        row = [lum(line, x) for x in range(0, w)]
        on = [x for x, v in enumerate(row) if v > 20]
        if len(on) < 40:
            print('row %d has no picture on it' % line)
            return 1
        margin = max(4, (on[-1] - on[0]) // 20)
        lo_x, hi_x = on[0] + margin, on[-1] - margin
        if hi_x - lo_x < 40:
            print('row %d is too narrow to measure' % line)
            return 1
        vals = [lum(line, x) for x in range(lo_x, hi_x)]
    else:
        line = int(rest[0]) if rest else w // 3
        # A column runs the height of the window, so unlike a row it meets
        # both the title bar and the status line, and both are text -- light
        # on dark, which is indistinguishable from the picture to anything
        # counting runs.
        #
        # The bottom margin used to be a fixed 90 pixels, which was the
        # status line of a fourteen-row window.  In a thirty-row window it
        # lands inside the picture instead, cuts a sample in half and leaves
        # the piece as a run: one run of 13 among twenty-five of 20, which
        # reads as an uneven grid and is a window edge.  Trimming to the
        # picture's own extent instead does not help either, because the
        # status line is part of what is lit.
        #
        # So the caller says how much to leave off the bottom; gridcheck
        # passes the cell height it measured, which is exactly what the
        # status line occupies, and a little more.
        top = 60
        bot = h - bottom
        if bot - top < 40:
            print('column %d is too short to measure' % line)
            return 1
        vals = [lum(y, line) for y in range(top, bot)]
    col = line
    lo, hi = min(vals), max(vals)
    if hi - lo < 40:
        print('%s %d is flat (%d..%d) -- nothing to measure, which at '
              'half a subpixel per sample is the right answer'
              % ('row' if across else 'column', col, lo, hi))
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
    # Four runs is the floor.  Two samples cannot show that every sample is
    # the same size: at eight subpixels a sample a short window holds three
    # and a half of them, and the two at the ends are cut off by where the
    # window was sampled and dropped.  Saying "even" from what is left would
    # be saying it from one measurement.
    if not light or not dark or len(runs) < 4:
        print('%s %d has too few runs to judge (%d)'
              % ('row' if across else 'column', col, len(runs)))
        return 1

    print('%s %d, %d runs' % ('row' if across else 'column', col,
                              len(runs)))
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
