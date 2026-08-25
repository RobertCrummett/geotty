"""Measure what actually got drawn in a screen capture.

    python tools\\shotmeasure.py shot.png

Prints one line describing the coloured block -- its size, where it sits, how
much of the window it covers, and how many distinct colours are in it -- and
exits 1 if nothing coloured is there at all.

The point is to close the loop that `shot.ps1` opens. A photograph proves a
terminal drew something, but only if somebody looks at it; a number can be
compared, recorded, and checked by a script that nobody is watching. Every
measurement in ROADMAP.md that says "drawn 420x420" came from counting pixels
this way, and doing it by hand each time is how a wrong threshold survives.

"Coloured" is deliberately crude: a pixel whose channels differ by enough that
it cannot be text, a background or a window frame. The viewer draws a colormap,
so its picture is saturated and the terminal's furniture is not. That
distinction is what makes a blank window -- the failure this is really looking
for -- unmistakable.

What it cannot tell you, and this is worth knowing before trusting a number
from it: whether the picture is a *picture*. Windows Terminal has no glyphs for
the sextant blocks and draws a replacement character in every cell instead --
in the foreground and background colours the cell asked for, so a capture of it
measures 42.8% coloured and four thousand colours, exactly like the frame it is
failing to be. Zoomed in, it is a grid of question marks. Use `-Keep` and look
when a text backend is the thing in question.

Telling those apart automatically looked easy and is not. The idea was to
average every cell-sized tile together: an identical glyph in every cell
survives that averaging and data does not. Prototyped and measured on the four
Windows Terminal captures, with the pitch found by autocorrelating the edge
energy, it does not separate them -- 0.084 for the tofu against 0.052, 0.049
and 0.046 for three real pictures, which is noise rather than a margin. The
pitch is the reason: the real cell is 14.3 pixels wide, so tiles cut at whole
pixels drift across the glyph and average it away just like data. Sub-pixel
alignment would fix it, and that is a bigger machine than looking at the
picture. Left undone deliberately.
"""
import sys

try:
    from PIL import Image
except ImportError:                                     # pragma: no cover
    sys.stderr.write("shotmeasure.py: needs Pillow (pip install pillow)\n")
    sys.exit(2)

SPREAD = 40      # how far apart the channels must be to count as colour
FLOOR = 60       # and how bright, so that near-black noise does not count
GREY = 70        # a pixel with no hue is still drawn if it is this bright

# Below this share of the window, call it blank.  Not zero, and not nearly
# zero: a capture of a terminal that drew nothing still catches the status
# line, a sliver of whatever window is behind it, an icon in the title bar.
# Measured on this machine: a backend that draws nothing comes to 0.4% and a
# backend that draws covers 45-51% of the window depending on its shape.  The
# gap is two orders of magnitude wide, so the line can sit anywhere sensible
# in it and five is sensible.
#
# Those numbers moved when greys started counting as drawn -- the chrome is
# grey too, which is the 0.4 rather than the 0.3 it used to be.  Both ends
# moved together and the gap did not narrow.
#
# What cannot be measured, and is not pretended otherwise: the *bounds* of a
# picture whose dark end matches the terminal's background.  A greyscale
# frame reports a block shorter than it is, because its darkest rows are
# indistinguishable from the window behind them -- 1074x819 where the frame
# is 1074x1074.  The drawn-or-blank verdict is the share of the whole window
# and is unaffected; only the block is approximate, and only for a picture
# that is dark on dark.
BLANK = 5.0


# A grey picture has no colour in it and is still a picture.
#
# This asked for a spread between the channels, which is a test for hue, and
# a greyscale frame has none: `--colors 16 --cmap gray` drew a perfectly
# readable picture -- four greys, structure everywhere -- and measured 0.01%,
# reported as NOTHING DREW.  That is the configuration the program itself
# recommends at that depth, so the tool could not see the case it most needed
# to.
#
# So: a pixel is part of the picture if it has hue, or if it is light enough
# not to be the terminal's background.  Chrome is light too -- a status line,
# a title bar -- but that is a percent or two of a window against the third
# a drawn frame covers, and BLANK sits between them by two orders of
# magnitude either way.
def drawn(p):
    return (max(p) - min(p) > SPREAD and max(p) > FLOOR) or max(p) > GREY


def coloured(p):        # the old name, for anything still calling it
    return drawn(p)


def span(counts, peak_fraction=0.5):
    """The longest unbroken stretch that is a real part of the block.

    Against the peak rather than an absolute number: a picture 200 pixels
    tall and one 800 pixels tall are both blocks, and a threshold tuned to
    one of them silently trims the other.

    Longest *unbroken* stretch, rather than first-to-last, because the frame
    has more than the raster in it. The colour bar sits below the picture with
    a gap of empty rows between them, and it is about half the picture's width
    -- which put it exactly on the peak_fraction line, so it joined the block
    or did not depending on a pixel here and there. The same backend at the
    same size measured 645 tall in one run and 718 in the next. A threshold
    that sits where the data is is not a threshold; taking the longest run
    moves the question to one the gap answers unambiguously.

    A dataset with a wide empty band across it would be split the same way and
    under-report its block.  That costs nothing where it matters: the
    drawn-or-blank verdict is the share of the whole window, not the block.
    """
    peak = max(counts) if counts else 0
    if peak == 0:
        return None, None

    best = (0, None, None)
    start = None
    for i, c in enumerate(counts):
        if c > peak * peak_fraction:
            if start is None:
                start = i
        elif start is not None:
            if i - start > best[0]:
                best = (i - start, start, i - 1)
            start = None
    if start is not None and len(counts) - start > best[0]:
        best = (len(counts) - start, start, len(counts) - 1)
    return best[1], best[2]


def main(argv):
    if len(argv) != 2:
        sys.stderr.write("usage: shotmeasure.py IMAGE\n")
        return 2
    try:
        im = Image.open(argv[1]).convert("RGB")
    except (OSError, ValueError) as e:
        sys.stderr.write("shotmeasure.py: cannot read %s: %s\n" % (argv[1], e))
        return 2

    w, h = im.size
    px = im.load()
    rows = [0] * h
    cols = [0] * w
    seen = set()
    total = 0
    for y in range(h):
        for x in range(w):
            p = px[x, y]
            if drawn(p):
                rows[y] += 1
                cols[x] += 1
                seen.add(p)
                total += 1

    share = 100.0 * total / (w * h)
    if share < BLANK:
        print("%s: %dx%d window, NOTHING DREW -- %.2f%% coloured, which is "
              "a blank picture with a little furniture in it"
              % (argv[1], w, h, share))
        return 1

    y0, y1 = span(rows)
    x0, x1 = span(cols)
    if x0 is None or y0 is None:
        print("%s: %dx%d window, %d coloured pixels but no block"
              % (argv[1], w, h, total))
        return 1

    print("%s: %dx%d window, block %dx%d at (%d,%d), %.1f%% coloured, "
          "%d distinct colours"
          % (argv[1], w, h, x1 - x0 + 1, y1 - y0 + 1, x0, y0,
             share, len(seen)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
