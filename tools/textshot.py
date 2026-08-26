"""What a text backend actually draws, without a terminal or a camera.

    python tools\\textshot.py FRAME.png SUBW SUBH [-o OUT.png]

`shot.ps1` photographs a real terminal and `shotmeasure.py` reduces the
photograph to a number, which is the only way to check the pixel backends.
The text backends need neither: their framebuffer *is* the cell grid, and what
reaches the screen is decided entirely by gfx_text.c's two-colour split.  So
the same answer can be had by running that split here, over the framebuffer
`rvbench --gfx sextant --cells 80x25 --png` writes.

What it prints, per run:

  cells          how many character cells the frame is
  solid          the share of them the split refuses to partition, because
                 the six subpixels are within a couple of levels of each
                 other -- these draw as one background colour and a space
  split          the share that carry a glyph
  flipped        the share whose decision differs from the cell to its left
                 or above.  This is the number that matters.  A smooth
                 picture should be smoothly solid or smoothly split; cells
                 alternating between the two are the speckle that makes a
                 gradient look wrong, and they cluster wherever the gradient
                 across one cell sits near the threshold.
  glyphs         distinct patterns used, out of the 2^(SUBW*SUBH) possible

With -o it also writes the picture as the terminal would show it, each cell
expanded back to its subpixels in the two colours the split chose, so the
speckle can be looked at as well as counted.

Two backends, two rules, and this has to use the right one for the grid it is
given.  The mosaic backends -- quadrant at 2x2 and sextant at 2x3 -- partition
a cell into two colour groups with split_cell().  The half-block backend does
not: at 1x2 there is one subpixel for the foreground and one for the
background, so both are exact and there is nothing to choose.  Running the
mosaic split over a 1x2 cell gives nearly the same answer, which is why it went
unnoticed, and "nearly" is not what a checker is for.

The rules are transcribed from src/terminal/gfx_text.c and have to stay in step
with it; test_sextant and the backend tests cover the C side, and the anchor
values this prints for the shipped frames are recorded in docs/TESTING.md.

That warning did not work.  split_cell was rewritten in the C -- one pass of
k-means replaced by the best cut along the cell's own colour axis -- and this
copy went on answering with the old rule, silently, including for numbers
already written into TESTING.md.  A comment saying two things have to stay in
step is not a check that they are, and the only reason it was caught is that
whoever changed the C went looking for copies of it afterwards.

So: what this prints is a model of the encoder, not the encoder.  The
authoritative comparison lives in test_two_colours_are_the_best_two, which
reads the bytes the C actually emitted and scores them against an exhaustive
search over every partition.  Use this for the picture and the shape of the
numbers; use the C test for whether the encoder is right.
"""
import struct
import sys
import zlib


def read_png(path):
    d = open(path, 'rb').read()
    assert d[:8] == b'\x89PNG\r\n\x1a\n', 'not a PNG'
    pos, idat, plte, hdr = 8, b'', None, None
    while pos < len(d):
        (ln,) = struct.unpack('>I', d[pos:pos + 4])
        typ = d[pos + 4:pos + 8]
        body = d[pos + 8:pos + 8 + ln]
        if typ == b'IHDR':
            hdr = struct.unpack('>IIBBBBB', body)
        elif typ == b'PLTE':
            plte = body
        elif typ == b'IDAT':
            idat += body
        pos += 12 + ln
    w, h, depth, colour, comp, filt, inter = hdr
    assert depth == 8 and inter == 0, hdr
    bpp = 3 if colour == 2 else 1
    raw = zlib.decompress(idat)
    out, prev, p = [], bytearray(w * bpp), 0
    for _ in range(h):
        f = raw[p]
        p += 1
        line = bytearray(raw[p:p + w * bpp])
        p += w * bpp
        for i in range(len(line)):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if f == 1:
                line[i] = (line[i] + a) & 255
            elif f == 2:
                line[i] = (line[i] + b) & 255
            elif f == 3:
                line[i] = (line[i] + (a + b) // 2) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
        prev = line
        if colour == 3:
            out.append([tuple(plte[v * 3:v * 3 + 3]) for v in line])
        else:
            out.append([tuple(line[i:i + 3]) for i in range(0, len(line), 3)])
    return w, h, out


def dist2(a, b):
    return sum((a[k] - b[k]) ** 2 for k in range(3))


def lum(p):
    return 2126 * p[0] + 7152 * p[1] + 722 * p[2]


def half_cell(px):
    """gfx_text.c half_draw, which is not a split at all.

    Two subpixels, one glyph: the top takes the foreground and the bottom the
    background, both exactly.  Equal halves need no glyph and draw as a space
    on that background, which is why mask 0 means solid here too.
    """
    top, bot = px[0], px[1]
    if top == bot:
        return 0, (0, 0, 0), bot
    return 1, top, bot


def split_cell(px):
    """gfx_text.c split_cell: returns (mask, fg, bg).  mask 0 means solid.

    Project onto the axis through the two most distant colours, sort, and
    take the best of the n-1 cuts across that order.  This replaced a single
    pass of k-means with farthest-pair seeding, which was optimal on all but
    0.7% of cells and badly wrong on those -- see the C, which carries the
    measurements.
    """
    n = len(px)
    far, ia, ib = -1, 0, 0
    for i in range(n):
        for j in range(i + 1, n):
            d = dist2(px[i], px[j])
            if d > far:
                far, ia, ib = d, i, j
    if far <= 12:
        return 0, (0, 0, 0), px[0]

    ax = [px[ib][k] - px[ia][k] for k in range(3)]
    proj = [sum(ax[k] * p[k] for k in range(3)) for p in px]
    order = sorted(range(n), key=lambda i: proj[i])   # stable, as the C is

    def sums(g):
        return [sum(px[i][k] for i in g) for k in range(3)]

    best, cut = None, 1
    for c in range(1, n):
        lo, hi = order[:c], order[c:]
        a = sum(v * v for v in sums(lo))
        b = sum(v * v for v in sums(hi))
        # |S0|^2/n0 + |S1|^2/n1, compared as a fraction: the scale factor
        # differs per candidate, so the numerators are not comparable alone.
        num, den = a * (n - c) + b * c, c * (n - c)
        if best is None or num * best[1] > best[0] * den:
            best, cut = (num, den), c

    lo, hi = order[:cut], order[cut:]
    mean = lambda g: tuple((s + len(g) // 2) // len(g) for s in sums(g))
    m0, m1 = mean(lo), mean(hi)
    if lum(m0) >= lum(m1):
        fgroup, fg, bg = lo, m0, m1
    else:
        fgroup, fg, bg = hi, m1, m0
    mask = 0
    for i in fgroup:
        mask |= 1 << i
    return mask, fg, bg


def write_png(path, w, h, rows):
    raw = b''.join(b'\0' + bytes(v for p in r for v in p) for r in rows)
    def chunk(t, b):
        return struct.pack('>I', len(b)) + t + b + \
            struct.pack('>I', zlib.crc32(t + b) & 0xffffffff)
    open(path, 'wb').write(
        b'\x89PNG\r\n\x1a\n'
        + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
        + chunk(b'IDAT', zlib.compress(raw, 6)) + chunk(b'IEND', b''))


def main():
    args = [a for a in sys.argv[1:] if a != '-o']
    out = None
    if '-o' in sys.argv:
        out = sys.argv[sys.argv.index('-o') + 1]
        args = args[:-1]
    path, sw, sh = args[0], int(args[1]), int(args[2])

    w, h, img = read_png(path)
    cols, rows = w // sw, h // sh
    grid = []
    for cy in range(rows):
        line = []
        for cx in range(cols):
            px = [img[cy * sh + sy][cx * sw + sx]
                  for sy in range(sh) for sx in range(sw)]
            line.append(half_cell(px) if (sw, sh) == (1, 2)
                        else split_cell(px))
        grid.append(line)

    solid = sum(1 for r in grid for c in r if c[0] == 0)
    flipped = 0
    for y in range(rows):
        for x in range(cols):
            me = grid[y][x][0] == 0
            if x and (grid[y][x - 1][0] == 0) != me:
                flipped += 1
            elif y and (grid[y - 1][x][0] == 0) != me:
                flipped += 1
    # How much the two colours per cell cost.  The framebuffer is what the
    # renderer produced; the grid above is what the terminal will show.  The
    # mean absolute difference between them is the price of the quantisation,
    # and it is the number that should move with zoom if the subcell grid is
    # beating against the raster sampling.
    err = emax = 0
    for cy in range(rows):
        for cx in range(cols):
            mask, fg, bg = grid[cy][cx]
            for i in range(sw * sh):
                want = img[cy * sh + i // sw][cx * sw + i % sw]
                got = fg if (mask >> i) & 1 else bg
                d = max(abs(want[k] - got[k]) for k in range(3))
                err += d
                if d > emax:
                    emax = d
    npx = cols * rows * sw * sh

    n = cols * rows
    print('%dx%d cells  solid %5.1f%%  split %5.1f%%  flipped %5.1f%%  '
          'glyphs %d/%d'
          % (cols, rows, 100.0 * solid / n, 100.0 * (n - solid) / n,
             100.0 * flipped / n,
             len({c[0] for r in grid for c in r}), 1 << (sw * sh)))
    print('  quantisation cost: mean %.2f levels per subpixel, worst %d'
          % (err / npx, emax))

    # How much of the picture is drawn from a different Unicode block.
    #
    # The sextant backend is the one place rv mixes two: sixty of its
    # sixty-four patterns are Legacy Computing (U+1FB00.., Unicode 13) and
    # four -- empty, full, left column, right column -- are Block Elements
    # (Unicode 1.0), because Unicode left those out of the run precisely
    # because characters for them already existed.  A terminal that draws one
    # family itself and takes the other from the font disagrees with itself
    # about where a cell's edges are, and the cells drawn from the smaller
    # family are the ones that look shifted.
    #
    # Empty and full cannot show it -- a space has no ink and a full block
    # fills the cell whatever its metrics -- so the number that matters is the
    # share of cells that are exactly a left or right column.
    if (sw, sh) == (2, 3):
        LEFT, RIGHT = 21, 42
        edge = sum(1 for r in grid for c in r if c[0] in (LEFT, RIGHT))
        blk = sum(1 for r in grid for c in r if c[0] in (0, 63, LEFT, RIGHT))
        print('  of those, Block Elements %5.1f%% (empty/full %5.1f%%, '
              'vertical halves %5.1f%%), Legacy Computing %5.1f%%'
              % (100.0 * blk / n, 100.0 * (blk - edge) / n,
                 100.0 * edge / n, 100.0 * (n - blk) / n))

    if out:
        pic = [[(0, 0, 0)] * (cols * sw) for _ in range(rows * sh)]
        for cy in range(rows):
            for cx in range(cols):
                mask, fg, bg = grid[cy][cx]
                for i in range(sw * sh):
                    pic[cy * sh + i // sw][cx * sw + i % sw] = \
                        fg if (mask >> i) & 1 else bg
        write_png(out, cols * sw, rows * sh, pic)
        print('wrote %s' % out)


main()
