"""vecdraw.c -- the composition of the two transforms a reading goes through.

Every reading is put on the screen through the raster's inverse geotransform
and then the view.  Both are affine, so the pair is one affine map, and doing
it as one saves the two divisions the view does per reading: measured by
gtybench on a million-reading survey at 1600x1000, 15.2 ms a frame as two
transforms against 9.7 as one.

The risk in that is algebra rather than speed.  A composition written down
wrong moves every reading by the same amount, which on screen looks like a
survey slightly out of place -- not like a bug -- and no differential check
in the vector suite would see it, because they all compare one frame against
another drawn the same wrong way.

Both mutations are ways of getting the algebra nearly right: the first drops
the view center out of the constant term, the second divides the y row by the
x scale.  The second survived until the group added for it drew a pass under
a screen pixel that is not square -- every fixture before that had an aspect
of 1, where the two scales are equal and the wrong one is the right one.
"""
SOURCE = 'src/render/vecdraw.c'
MUTATIONS = [
    ('the view center left out of the composed constant',
     '    m->ax  = (inv.a[0] - v->cx) / sx + v->w * 0.5;',
     '    m->ax  = inv.a[0] / sx + v->w * 0.5;'),

    ('the y row scaled by the x scale',
     '''    m->ay  = (inv.a[3] - v->cy) / sy + v->h * 0.5;
    m->by  = inv.a[4] / sy;
    m->cy_ = inv.a[5] / sy;''',
     '''    m->ay  = (inv.a[3] - v->cy) / sy + v->h * 0.5;
    m->by  = inv.a[4] / sx;
    m->cy_ = inv.a[5] / sx;''',),
]
