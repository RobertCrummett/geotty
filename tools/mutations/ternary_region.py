"""app.c -- a box over a ternary stretches all three channels too.

The same rule as ternary_auto.py, one keypress further in.  Region mode's
own prompt reads "region: hjkl sizes it, a stretches to it, z zooms to it,
v clears", and "it" is the picture in the box, which in this mode is three
datasets.  `a` there stretched one of them and left the other two spanning
whatever they last spanned -- the blue-and-pink survey again, with a
rectangle drawn on it.

The box is in the current raster's samples and the other two channels are
their own grids at their own cell sizes.  The Eagle radiometrics happen to
share a cell, but nothing says three channels must, and :layers exists
because they often do not.  So the corners go out to the ground and back
into each channel's pixels, and each channel is read at the level its own
view is drawn from -- the same rule the statistics already follow, which is
that a number reported must be a number the screen is showing.

The fixtures make the property arithmetic: three files of the same ground
at 10, 5 and 20 meters, value equal to column plus row, so one square of
ground is 20, 40 and 10 samples across and the three answers have to come
out as 1 : 2 : 0.5.  A single measurement copied three times gives 1:1:1,
and three measurements through the current channel's window give 1:1:1 as
well.  That ratio is what the second and third mutations below break.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('the branch never taken, so a box stretches one channel of three',
     "        if (a->ternary && a->nds > 2) {\n"
     "            int n = ternary_region_range(a, ch == 'A');",
     "        if (0) {\n"
     "            int n = ternary_region_range(a, ch == 'A');"),

    ('the box read in the current channel\'s samples in every file',
     '        gty_gt_apply(&inv, gx0, gy0, &ax, &ay);\n'
     '        gty_gt_apply(&inv, gx1, gy1, &bx, &by);',
     '        ax = x0; ay = y0; bx = x1; by = y1;'),

    ('one channel measured three times',
     '        if (!gty_render_stats(d->cache, d->raster,\n'
     '                             gty_view_level(&v, d->raster->nlevels),',
     '        if (!gty_render_stats(a->cache, a->raster,\n'
     '                             gty_view_level(&v, d->raster->nlevels),'),

    ('A given the same answer as a, so the box has one range and not two',
     '        d->vmin = full ? st.min : st.lo;\n'
     '        d->vmax = full ? st.max : st.hi;',
     '        d->vmin = st.lo;\n'
     '        d->vmax = st.hi;'),

    ('the live channel left holding what it had before the box',
     '    load_dataset(a);\n'
     '    return done;',
     '    return done;'),
]
