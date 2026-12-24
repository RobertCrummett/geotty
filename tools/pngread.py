"""One PNG reader for the tools that measure a picture.

    from pngread import read
    w, h, rows = read('shot.png')      # rows[y][x] is an (r, g, b) tuple

Three tools grew their own copy of this within a day of each other --
textshot.py had one, and runmeasure.py and cellmeasure.py were each written
with another -- and all three were the same forty-odd lines: walk the
chunks, inflate the IDATs, undo the five row filters, expand a palette.
Three copies of an unfilter loop is three places for a Paeth predictor to be
subtly wrong in, and only one of them would be under test at a time.

It reads what `shot.ps1` writes and what `gtybench --png` writes, which is
all these tools are ever pointed at: eight bits a channel, no interlace,
truecolor or palette, with or without alpha.  Anything else is refused
rather than half-decoded, because a measurement taken from a
misinterpreted image is worse than no measurement.

Not shared with pngcheck.py, deliberately.  That one exists to read geotty's own
PNG writer back with an implementation that owes it nothing, and a decoder
shared with the tools geotty's pictures are measured by is a decoder that could
drift toward the encoder it is meant to be checking.
"""
import struct
import zlib


def read(path):
    """(width, height, rows) with rows[y][x] an (r, g, b) tuple."""
    d = open(path, 'rb').read()
    if d[:8] != b'\x89PNG\r\n\x1a\n':
        raise ValueError('%s: not a PNG' % path)

    pos, idat, plte = 8, b'', None
    w = h = depth = color = None
    while pos < len(d):
        (ln,) = struct.unpack('>I', d[pos:pos + 4])
        typ = d[pos + 4:pos + 8]
        body = d[pos + 8:pos + 8 + ln]
        if typ == b'IHDR':
            w, h, depth, color, _c, _f, interlace = struct.unpack(
                '>IIBBBBB', body[:13])
            if depth != 8:
                raise ValueError('%s: %d bits a channel, expected 8'
                                 % (path, depth))
            if interlace:
                raise ValueError('%s: interlaced' % path)
        elif typ == b'PLTE':
            plte = body
        elif typ == b'IDAT':
            idat += body
        elif typ == b'IEND':
            break
        pos += 12 + ln

    if w is None:
        raise ValueError('%s: no header' % path)
    nch = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}.get(color)
    if nch is None:
        raise ValueError('%s: color type %d' % (path, color))
    if color == 3 and plte is None:
        raise ValueError('%s: palette image with no palette' % path)

    raw = zlib.decompress(idat)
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
                est = a + b - c
                da, db, dc = abs(est - a), abs(est - b), abs(est - c)
                line[x] = (line[x] +
                           (a if (da <= db and da <= dc)
                            else (b if db <= dc else c))) & 255
        prev = line
        if color == 3:
            rows.append([tuple(plte[v * 3:v * 3 + 3]) for v in line])
        elif color == 0:
            rows.append([(v, v, v) for v in line])
        else:
            rows.append([tuple(line[i:i + 3])
                         for i in range(0, stride, nch)])
    return w, h, rows


def lum(p):
    """Rec. 601, the same weights the terminal code uses."""
    return (p[0] * 299 + p[1] * 587 + p[2] * 114) // 1000
