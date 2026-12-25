"""draw.c -- the other dataset put on for a frame, and the curve.

And the two faults a swipe had until this was written: the other survey
drawn through the current one's view, and a picture saved before the other
file's tiles had arrived.
"""
SOURCE = 'src/app/draw.c'
SUITE = 'looking'
MUTATIONS = [
    ('the other dataset over the wrong ground',
     '    relink(&a->view, was, a->raster);\n    a->shade_z_used = 0.0;'
     '          /* measured on the other surface */',
     '    a->shade_z_used = 0.0;'),
    ('the view not put back', '    a->view = *held;\n', '    (void)held;\n'),
    ('blinking under a selection',
     '''a->panel ||
        GTY_SELECTING(a))
        return -1;''', '''a->panel)
        return -1;'''),
    ('a survey in a swipe drawn through the current one\'s view',
     'gty_render_vector(&a->scratch, d->raster, &v, &o, 0, w - 1);',
     'gty_render_vector(&a->scratch, d->raster, &a->view, &o, 0, w - 1);'),
    ('a half-size frame asking where the readout is',
     'if (a->curve && !a->frame_coarse) curve_measure(a, 0, NULL);',
     'if (a->curve) curve_measure(a, 0, NULL);'),
    ('a curve drawn through one band',
     'return a->curve && a->curve_n > 1 &&', 'return a->curve &&'),
    ('off the data reported as a hole in it',
     'inside ? "nodata" : "--"', '"nodata"'),
]
