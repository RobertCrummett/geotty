"""render.c -- the overlay: how deep its halo is, and its plate.

An overlay is two tones, ink and a dark behind it, so that it reads over data
of any colour.  On the mosaic backends a character cell is two framebuffer
pixels wide and three tall, and a cell can be drawn in two colours -- so if a
cell ever holds ink, halo and data at once, one of the three is lost and the
arithmetic that chooses which does not know that two of them are an overlay.

The whole of the fix is geometric: reach far enough that the case never
arises.  These are the ways of reaching not quite far enough, which all still
draw something that looks nearly right.

    python tools\\mutate.py src\\render\\render.c tools\\mutations\\overlay.py
"""
SOURCE = 'src/render/render.c'
MUTATIONS = [
    ('the halo one pixel deep, as it was',
     '''static const int HALO_OFF[14][2] = {
    {-1,-2}, {0,-2}, {1,-2},
    {-1,-1}, {0,-1}, {1,-1},
    {-1, 0},         {1, 0},
    {-1, 1}, {0, 1}, {1, 1},
    {-1, 2}, {0, 2}, {1, 2},
};''',
     '''static const int HALO_OFF[14][2] = {
    {-1,-1}, {0,-1}, {1,-1},
    {-1, 0},         {1, 0},
    {-1, 1}, {0, 1}, {1, 1},
    {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0},
};'''),

    ('the halo deep enough downwards and not upwards',
     '    {-1,-2}, {0,-2}, {1,-2},\n',
     '    { 0, 0}, {0, 0}, {0, 0},\n'),

    ('the plate no taller than the bar, so the label sits on the data',
     'int hi_y = y0 + bh + 2 * tscale + GLYPH_H * tscale + 2;',
     'int hi_y = y0 + bh;'),

    ('the plate the width of the label, ignoring a longer bar',
     'int wide = px > tw ? px : tw;',
     'int wide = tw;'),

    ('the plate flush with the ink instead of clear of it',
     '''        fill_rect(img, x0 - 1, lo_y, wide + 2, hi_y - lo_y,
                  HALO_RGB[0], HALO_RGB[1], HALO_RGB[2]);''',
     '''        fill_rect(img, x0, lo_y + 2, wide, hi_y - lo_y - 4,
                  HALO_RGB[0], HALO_RGB[1], HALO_RGB[2]);'''),

    ('the line where the survey stops back to four neighbours',
     '''            for (k = 0; k < 14 && !near; k++) {
                int nx = x + HALO_OFF[k][0], ny = y + HALO_OFF[k][1];

                if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
                near = img->have[(size_t)ny * w + nx] != 0;
            }''',
     '''            (void)k;
            near = (x > 0     && hv[x - 1]) || (x + 1 < w && hv[x + 1]) ||
                   (y > 0     && hv[x - w]) || (y + 1 < h && hv[x + w]);''',
     'the outline is bounded at one lost cell rather than none, because the '
     'one that is left is a real three-into-two where the data passes above '
     'the colour ramp; four neighbours costs a second, which is inside the '
     'bound.  Measured: 2 cells of 836 against 1 of 994, and the worst error '
     '46,128 against 13,068.  A tighter bound would be a bound on the ramp '
     'happening to sit where it does.'),

    ("the k's arm detached again",
     "{ 'k', { 4, 5, 7, 5, 5 } },",
     "{ 'k', { 4, 5, 6, 5, 5 } },"),
]
