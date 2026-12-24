"""The character cell, in screen pixels, from a photograph of full blocks.

    python tools\\cellmeasure.py SHOT.png

Prints "WxH".  The subject is a block of U+2588 -- a glyph that inks the
whole cell -- so the ink is a solid rectangle and its size divided by the
number of rows and columns drawn is the cell.

This exists because a tool that photographs a terminal at a chosen font size
cannot otherwise know what cell that font size gives.  Asking geotty is no good:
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
import sys

from pngread import lum, read


def main(argv):
    if len(argv) < 4:
        print('usage: cellmeasure.py SHOT.png COLS ROWS')
        return 2
    w, h, rows = read(argv[1])
    cols, nrows = int(argv[2]), int(argv[3])

    # The bounding box of the bright rectangle, below the title bar.
    top = 40
    xs = [x for x in range(w)
          if any(lum(rows[y][x]) > 140 for y in range(top, h, 3))]
    ys = [y for y in range(top, h)
          if any(lum(rows[y][x]) > 140 for x in range(0, w, 3))]
    if len(xs) < cols or len(ys) < nrows:
        print('no block of full cells found')
        return 1
    cw = (xs[-1] - xs[0] + 1) / float(cols)
    ch = (ys[-1] - ys[0] + 1) / float(nrows)
    print('%dx%d' % (int(round(cw)), int(round(ch))))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
