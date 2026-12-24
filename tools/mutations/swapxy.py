"""vector.c, app.c, session.c -- reading the coordinate columns the other way.

A delimited survey with no header, whose two coordinate columns both fit
inside ninety degrees, cannot be told apart by anything in it.  pick_xy in
xyz.c says so at length and takes the file's own order; that is a guess, and
until :swapxy there was nothing to do about it -- the viewer said the survey
might be on its side and named no remedy, because there was none to name.

What makes the command checkable is that the same survey exists both ways.
The test writes the real numbers with a header and without; the headed one is
read correctly by rules :swapxy has no part in, and the assertion is that
after :swapxy the headerless one agrees with it on the geotransform, to the
digit.  "Something changed" would not do: three of the four mutations below
change something.

Measured on data/south_africa: africa.ast opens at origin -34.9960 32.7467,
africa.xyz at 11.9083 -17.3333, and after :swapxy the .ast prints the second
to every digit either prints.
"""
SOURCE = 'src/data/vector.c'
MUTATIONS = [
    ('the arrays swapped and the raster face left describing the old extent',
     '''    t = v->x; v->x = v->y; v->y = t;
    v->swapped = !v->swapped;
    gty_vector_finish(v);
    shape_raster(r, v);''',
     '''    t = v->x; v->x = v->y; v->y = t;
    v->swapped = !v->swapped;
    gty_vector_finish(v);'''),

    ('the extent transposed but the points left as they were',
     '''    t = v->x; v->x = v->y; v->y = t;
    v->swapped = !v->swapped;''',
     '''    v->swapped = !v->swapped;'''),

    ('the swap not recorded, so a session brings the survey back on its side',
     '''    v->swapped = !v->swapped;
    gty_vector_finish(v);''',
     '''    gty_vector_finish(v);'''),

    ('the derived quantities not recomputed from the swapped points',
     '''    gty_vector_finish(v);
    shape_raster(r, v);''',
     '''    shape_raster(r, v);'''),
]
