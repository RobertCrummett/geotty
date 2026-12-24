"""draw.c -- the line round the edge of the data, and its switch.

The border says where the survey stops.  It was drawn unconditionally in
four places and had no command at all; now it has one, and the way for
that to go wrong quietly is for the switch to be read in three of the
four.
"""
SOURCE = 'src/app/draw.c'
MUTATIONS = [
    # The plain-raster path, which is the one every ordinary frame takes.
    # Quoted with the line after it because the same call appears in the
    # ternary, stacked and difference paths too, and a mutation has to
    # name exactly one place.
    ('the border drawn whatever the switch says',
     '    if (a->border && !gty_raster_vector(a->raster))\n'
     '        gty_render_outline(&a->img, EDGE_RGB);',
     '    if (!gty_raster_vector(a->raster))\n'
     '        gty_render_outline(&a->img, EDGE_RGB);'),

    ('points and lines outlined too, so every line is drawn twice',
     '    if (a->border && !gty_raster_vector(a->raster))',
     '    if (a->border)'),
]
