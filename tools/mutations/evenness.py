"""render.c -- whether the picture is even, and whether it is right.

A cell that looks shifted by half a cell is a cell drawn a different width
from its neighbors.  Nearest-neighbor magnification allows exactly two run
lengths, floor(1/step) and ceil(1/step), and nothing else; the first
mutations here are plausible ways to produce a third.

The one that matters most is the y step taken from the x one.  That is the
bug the sextant complaint would have if it were geotty's fault: a 2x3
subdivision is the only backend whose two axes differ by more than the
character cell's own shape, so a renderer that assumed one step for both
would look right in ansi and quadrant and wrong in sextant, at some zooms
and not others.

The rest are about the walk through the tile cache rather than the shape of
the output, and they are why test_every_pixel_holds_the_sample_it_should
sweeps odd window sizes.  With a fixed 80x25 window none of them was caught,
however many zooms and positions were swept: the corrections inside
x_reaching were never reached at all.  Counting them found that one test in
the whole suite reached them -- the one that resizes the window -- because an
odd pixel width puts a half into the row origin and that is what decides
whether a tile boundary lands close enough to a pixel boundary for the
rounding to matter.
"""
SOURCE = 'src/render/render.c'

MUTATIONS = [
    # The whole point of a separate step_y.  Right for a square subcell,
    # wrong for 2x3 on any cell that is not exactly 2/3 as wide as it is
    # tall -- which is every font anyone uses.
    ('rows stepped by the column step',
     '        int64_t  ly = gty_render_sample_at(y_origin, step_y, y);\n',
     '        int64_t  ly = gty_render_sample_at(y_origin, step, y);\n'),

    # Hoisting the sample out of the run: the kind of change that looks like
    # an optimization and draws a whole tile-run as one sample.
    ('the whole run drawn from the sample at its start',
     '''                for (int i = x; i < x_end; i++) {
                    int64_t slx = gty_render_sample_at(x_origin, step, i)
                                  >> shift;
                    float   value = row[slx % tw];

                    vout[i] = gty_raster_is_nodata(r, value) ? NOVALUE : value;''',
     '''                for (int i = x; i < x_end; i++) {
                    int64_t slx = gty_render_sample_at(x_origin, step, x)
                                  >> shift;
                    float   value = row[slx % tw];

                    vout[i] = gty_raster_is_nodata(r, value) ? NOVALUE : value;'''),

    # Overshoot is the harmful direction: the run runs one pixel into the
    # next tile and that pixel is read from this one at the same offset, a
    # whole tile's width away from where it belongs.
    ('the run boundary not walked back',
     '''    while (x > from &&
           (double)gty_render_sample_at(x_origin, step, x - 1) >= target)
        x--;
''',
     ''),

    # Undershoot is not.  The caller recomputes lx and resolves again for
    # whatever is left of the row, so ending a run early costs a resolve and
    # never a wrong pixel: 1,088,420 tile-run resolves across the suite with
    # this line, 1,097,137 without.  Kept as an optimization, and named here
    # as one so that a run of this file does not report the same gap for
    # ever.
    ('the run boundary not walked forward',
     '''    while (x < wmax &&
           (double)gty_render_sample_at(x_origin, step, x) < target)
        x++;
''',
     '',
     'ending a run early is corrected by the caller resolving again; it '
     'costs 0.8% more tile-run resolves and no wrong pixel'),

    # And this one survives *because* of the line above: floor undershoots,
    # the forward walk puts it back.  Two mechanisms doing one job, which is
    # worth knowing before either is touched.
    ('the run boundary rounded down instead of up',
     '    double xf = ceil((target - x_origin) / step);\n',
     '    double xf = floor((target - x_origin) / step);\n',
     'the forward walk above corrects an undershoot, so ceil and floor are '
     'indistinguishable from the output while both are present'),

    # Half a step of origin is a uniform shift of the whole picture, which is
    # a different complaint from an uneven one: every run keeps its length
    # and only the phase changes.  Caught, but by the readout and
    # zoom-geometry tests rather than by either test here -- evenness and
    # position are separate properties and need separate checks.
    ('the origin shifted half a pixel',
     '    *ox = (v->cx / lscale) + (0.5 - iw * 0.5) * *step_x;\n',
     '    *ox = (v->cx / lscale) + (1.0 - iw * 0.5) * *step_x;\n'),
]
