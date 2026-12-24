"""draw.c -- the distribution, and what it is the distribution of.

The overlay makes four claims a reader can act on: it is the values on
screen, each bar is the color the picture is giving that value, bars
outside the display range are gray so you can see what is being flattened,
and with a region up it is the region instead.  Measured on
22103_mag_a1.gdb at 1000x750: with `range -100 0` over data spanning
-259 to 142, the baseline row is 23 colored against 225 gray; drawing a
region changes 30 per cent of the panel's pixels.

Each of those is silent when it breaks.  A distribution of the wrong
region still looks like a distribution.
"""
SOURCE = 'src/app/draw.c'
MUTATIONS = [
    ('the region ignored, so the distribution is always the whole view',
     '        if (GTY_SELECTING(a)) region_box(a, &x0, &y0, &x1, &y1);\n'
     '        else           gty_view_bounds(&a->view, &x0, &y0, &x1, &y1);',
     '        gty_view_bounds(&a->view, &x0, &y0, &x1, &y1);'),

    ('the whole view ignored, so it is only ever a region',
     '        if (GTY_SELECTING(a)) region_box(a, &x0, &y0, &x1, &y1);\n'
     '        else           gty_view_bounds(&a->view, &x0, &y0, &x1, &y1);',
     '        region_box(a, &x0, &y0, &x1, &y1);'),
]
