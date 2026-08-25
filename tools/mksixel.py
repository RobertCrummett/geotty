"""Write a solid Sixel rectangle of an exact size, to measure what a terminal
does with one.

    python tools\\mksixel.py 300 300 sq.sixel
    tools\\shot.ps1 -Terminal wt -Command "type sq.sixel & timeout /t 25 > nul"

The point is that nothing else is in the way. A frame from the viewer has a
fit, a colormap, overlays and a status line in it, so when the picture on
screen is not the size it should be there is no telling which of them was
wrong. A rectangle of a stated size and one colour has exactly one thing to
measure, and the answer is a scale factor.

That is how the 1.4 in ROADMAP.md was arrived at: Windows Terminal reports a
nominal 10x20 cell and draws Sixel scaled by the ratio of its real cell to
that nominal one, which the ladder 300 -> 600 -> 900 -> 1200 shows exactly.

Sixel is six pixels of one column per character, bottom bit first, so a solid
band is one character repeated: 0x3f + a mask of the rows that are on.
"""
import sys


def main(argv):
    if len(argv) != 4:
        sys.stderr.write("usage: mksixel.py WIDTH HEIGHT OUT.sixel\n")
        return 2
    try:
        w, h = int(argv[1]), int(argv[2])
    except ValueError:
        sys.stderr.write("mksixel.py: WIDTH and HEIGHT must be whole numbers, "
                         "got %r and %r\n" % (argv[1], argv[2]))
        return 2
    if w < 1 or h < 1 or w > 10000 or h > 10000:
        sys.stderr.write("mksixel.py: %dx%d is outside 1x1..10000x10000\n"
                         % (w, h))
        return 2

    out = argv[3]
    # P0;1;0q  -- 1:1 aspect, transparent background, no grid.
    # "1;1;W;H -- raster attributes: square pixels, and the size in pixels,
    #             which is the number the measurement is against.
    parts = ['\x1bP0;1;0q"1;1;%d;%d' % (w, h), '#0;2;100;100;100']
    for band in range((h + 5) // 6):
        rows = min(6, h - band * 6)
        parts.append('#0' + chr(0x3f + (1 << rows) - 1) * w)
        parts.append('-')
    parts.append('\x1b\\')

    body = ''.join(parts)
    try:
        with open(out, 'wb') as fp:
            fp.write((body + '\n').encode('ascii'))
    except OSError as e:
        sys.stderr.write("mksixel.py: cannot write %s: %s\n" % (out, e))
        return 1
    print("%s: %dx%d, %d bytes" % (out, w, h, len(body)))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
