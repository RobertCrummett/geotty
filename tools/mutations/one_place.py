"""vector.c -- a file with one place in it.

There is no extent to fit a window to, so shape_raster makes one, and both
halves of that can be wrong: how wide a cell is, which depends on whether
the numbers are degrees, and that the place is in the middle.
"""
SOURCE = 'src/data/vector.c'
SUITE = 'vector las'
MUTATIONS = [
    ('one place sized as though it had an extent',
     '    if (!(w > 0.0) && !(h > 0.0)) {',
     '    if (0) {'),
    ('a window a hundred degrees wide',
     '? 1e-5 : 1.0;',
     '? 1.0 : 1.0;'),
    ('the place in the corner, east and west',
     'v->extent.xmin - (w > 0.0 || h > 0.0 ? 0.5 : 50.5) * cell;',
     'v->extent.xmin;'),
    ('the place in the corner, north and south',
     'v->extent.ymax + (w > 0.0 || h > 0.0 ? 0.5 : 50.5) * cell;',
     'v->extent.ymax;'),
]
