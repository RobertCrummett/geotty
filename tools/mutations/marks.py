"""draw.c -- the list panels, and whether they say what they list.

Two of them had the same fault and it is the fault a list can have:
naming a thing without identifying it.  :marks printed the letters,
which are the one thing the reader already knows -- what they want an
hour later is which of a, b and c was which anomaly.  :ls printed "[no
session]" against every buffer nobody had written yet, so three of them
differed only by an EPSG code.  Both look completely correct in a
photograph until you ask what you were going to do with the answer.
"""
SOURCE = 'src/app/draw.c'
MUTATIONS = [
    # A list panel that says what to press but not where to read more.
    # Three of the four named a topic and one did not, which is how the
    # shapes drifted apart in the first place.
    ('the marks panel naming no topic to read',
     "  'KEY jumps, mKEY sets one   (:h marks)",
     "  'KEY jumps, mKEY sets one"),

    ('the messages panel naming no topic to read',
     '  :log FILE writes these to a file too   (:h logging)',
     '  :log FILE writes these to a file too'),

    # The buffer list back to naming nothing.  Every unwritten buffer
    # reads the same, which is the state this replaced.
    ('a buffer list that does not say what is in the buffer',
     '            else if (nds == 1)',
     '            else if (0)'),

    # And the other way: the dataset name shown over a session the user
    # named and writes back to.
    ('the name the user chose lost to the file underneath it',
     '            if (path[0])',
     '            if (0)'),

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
