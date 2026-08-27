"""draw.c -- the marks panel says where each mark is.

:marks used to print the letters on the status line, and the letters are
the one thing a reader already knows.  What the panel adds is the ground
position and the zoom, so both are mutated: a list that gets either wrong
is worse than the status line it replaced, because it looks authoritative.
"""
SOURCE = 'src/app/draw.c'
MUTATIONS = [
    ("the mark's position read through the geotransform sideways",
     'sc_gt_apply(&a->raster->gt, k->cx, k->cy, &wx, &wy);\n'
     '                snprintf(where, sizeof where, "%.2f %.2f", wx, wy);',
     'sc_gt_apply(&a->raster->gt, k->cy, k->cx, &wx, &wy);\n'
     '                snprintf(where, sizeof where, "%.2f %.2f", wx, wy);'),

    ('the zoom printed the wrong way round',
     'if (k->scale > 1.0)\n'
     '                snprintf(zoom, sizeof zoom, "1:%.3g", k->scale);',
     'if (k->scale < 1.0)\n'
     '                snprintf(zoom, sizeof zoom, "1:%.3g", k->scale);'),
]
