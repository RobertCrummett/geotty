"""gfx_text.c -- which corner of the framebuffer is which corner of the cell.

The one thing about a text backend rv does not get to decide.  Unicode says
BLOCK SEXTANT-1 is the top left and they number in reading order, so a
framebuffer with one lit subpixel has exactly one right glyph.

Every mutation here rearranges a cell's contents inside the cell while
leaving the picture the right colours in roughly the right places -- which is
what "shifted up and over by half a cell" looks like, and is the reason this
is checked against the standard rather than against another part of rv.
"""

MUTATIONS = [
    # Row-major becomes column-major.  A 2x2 cell survives this as a
    # transpose; a 2x3 cell rearranges into something that is not even a
    # transpose, because the shapes differ.
    ('subpixels gathered down the columns instead of along the rows',
     '''            for (int sy = 0; sy < sh; sy++) {
                int y = cy * sh + sy;
                for (int sx = 0; sx < sw; sx++) {
                    int x = cx * sw + sx;
''',
     '''            for (int sx = 0; sx < sw; sx++) {
                int x = cx * sw + sx;
                for (int sy = 0; sy < sh; sy++) {
                    int y = cy * sh + sy;
'''),

    # The mask numbered from the other end: the cell is drawn upside down and
    # back to front, which on smooth data still looks like data.
    ('the mask bits numbered from the far end',
     '            if ((j < cut ? 0 : 1) == hi) mask |= 1 << order[j];\n',
     '            if ((j < cut ? 0 : 1) == hi) mask |= 1 << (n - 1 - order[j]);\n'),

    # The two half blocks are the only place the sextant table leaves the
    # arithmetic, and they are the two easiest to put back to front.
    ('the two half blocks substituted the wrong way round',
     '''        else if (v == SX_LEFT_HALF)  c = 0x258c;    /* left half block  */
        else if (v == SX_RIGHT_HALF) c = 0x2590;    /* right half block */''',
     '''        else if (v == SX_LEFT_HALF)  c = 0x2590;    /* left half block  */
        else if (v == SX_RIGHT_HALF) c = 0x258c;    /* right half block */'''),

    # One past the start of the block: every sextant glyph becomes its
    # neighbour, which is a picture of the right shape drawn one pattern out
    # everywhere.
    ('the sextant block started one codepoint late',
     '    unsigned cp = 0x1FB00;\n',
     '    unsigned cp = 0x1FB01;\n'),

    # And the quadrant table, where the two single corners that are easiest
    # to confuse are the two diagonal ones.
    ('the quadrant table with two corners exchanged',
     '''        0x259d,   /* .#..  upper right        */''',
     '''        0x2596,   /* .#..  upper right        */'''),
]
