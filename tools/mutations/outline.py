SOURCE = 'src/render/render.c'
MUTATIONS = [
    # The selection rectangle, drawn somewhere other than the selection.
    # The statistics and the box are two answers to one question: a
    # rectangle a few pixels out leaves every number right and the picture
    # lying about which ground they came from.  Measured on real data --
    # :region 430000 4170000 450000 4185000 on 22103_mag_a1.gdb at 900x700
    # puts its four edges within 0.3 pixels of where the coordinates say.
    ('the selection box drawn a few pixels off',
     '    outline(img, x0,     y0,     x1,     y1,     LIGHT);',
     '    outline(img, x0 + 3, y0,     x1 + 3, y1,     LIGHT);'),

    # And the pair reduced to one tone, which is invisible against half
    # the colormaps -- white vanishes on the top of viridis.
    ('one outline instead of the contrasting pair',
     '    outline(img, x0 - 1, y0 - 1, x1 + 1, y1 + 1, DARK);',
     '    ;'),

    ('the line drawn on the data side instead of the empty one',
     'if (hv[x]) continue;',
     'if (!hv[x]) continue;'),
    # The vertical half of the box.  With only this row consulted the line
    # still appears -- along every left and right edge -- which is why it
    # is worth a check rather than an eye.
    ('a boundary along one axis only',
     '''            near = r2[x];
            if (r1) near |= r1[x];
            if (r3) near |= r3[x];
            if (r0) near |= r0[x];
            if (r4) near |= r4[x];''',
     '            near = r2[x];'),
    ('every empty pixel painted, not just the edge',
     'if (!near) continue;',
     '(void)near;'),
    # Written as a zero rather than as nothing at all.  Dropping the
    # statement leaves hout initialized and never referenced, which this
    # build treats as an error -- so the mutation answered "did not build"
    # for as long as it existed, which reads like a verdict and is not one.
    ('the mask never set, so nothing is ever an edge',
     'if (hout) hout[i] = 1;',
     'if (hout) hout[i] = 0;'),
    ('the mask left over from the last frame',
     'if (have) memset(have, 0, (size_t)iw * (size_t)ih);',
     '(void)0;'),
]
