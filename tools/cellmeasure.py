"""The character cell, in screen pixels, from a photograph of full blocks.

    python tools\\cellmeasure.py SHOT.png

Prints "WxH".  The subject is a block of U+2588 -- a glyph that inks the
whole cell -- so the ink is a solid rectangle and its size divided by the
number of rows and columns drawn is the cell.

This exists because a tool that photographs a terminal at a chosen font size
cannot otherwise know what cell that font size gives.  Asking rv is no good:
run without a terminal, to print an answer, it falls back to a default cell
and answers for that one instead of for the one in the picture.  Everything
in gridcheck.ps1 compared a prediction made for a 10x20 cell against a
photograph taken at whatever the font actually gave, and agreed anyway,
because every font size tried happened to give a cell exactly twice as tall
as it was wide -- 9x18, 10x20, 11x22, 12x24, 14x28 -- and the answer is the
same for all of those.  Font size 20 gives a cell 39 tall on the same font,
and there the agreement would have been an accident that stopped.

Takes the number of rows and columns of blocks from the picture rather than
being told: the ink is one rectangle, and how many cells it spans is what
the caller drew.
"""
import struct
import sys
import zlib


def load(path):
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
    if len(argv) < 4:
        print('usage: cellmeasure.py SHOT.png COLS ROWS')
        return 2
    w, h, ct, nch, pal, rows = load(argv[1])
    cols, nrows = int(argv[2]), int(argv[3])

    def lum(y, x):
        if ct == 3:
            v = rows[y][x]
            r, g, b = pal[v * 3], pal[v * 3 + 1], pal[v * 3 + 2]
        else:
            o = x * nch
            r, g, b = rows[y][o], rows[y][o + 1], rows[y][o + 2]
        return (r * 299 + g * 587 + b * 114) // 1000

    # The bounding box of the bright rectangle, below the title bar.
    top = 40
    xs = [x for x in range(w)
          if any(lum(y, x) > 140 for y in range(top, h, 3))]
    ys = [y for y in range(top, h)
          if any(lum(y, x) > 140 for x in range(0, w, 3))]
    if len(xs) < cols or len(ys) < nrows:
        print('no block of full cells found')
        return 1
    cw = (xs[-1] - xs[0] + 1) / float(cols)
    ch = (ys[-1] - ys[0] + 1) / float(nrows)
    print('%dx%d' % (int(round(cw)), int(round(ch))))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
