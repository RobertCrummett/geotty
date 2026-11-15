"""vecdraw.c -- the points must be colored exactly as the tiles are.

The renderer that walks readings shares rv_render_color with the renderer
that walks tiles, and the sharing is the point: a third private copy grew
here once, without the spread table, and :spread log on a line survey bent
the color bar while every point stayed linear.  Each mutation here is a way
for the two renderers to drift apart again.
"""
SOURCE = 'src/render/vecdraw.c'
MUTATIONS = [
    ('the points colored without the spread',
     '''                rv_render_color(rgb, o->cmap, (double)value, o->vmin, norm,
                                 o->invert, o->tf);''',
     '''                rv_render_color(rgb, o->cmap, (double)value, o->vmin, norm,
                                 o->invert, NULL);'''),
    ('a reading with no value colored as a value',
     '''            if (isfinite(value))''',
     '''            if (1)'''),
]
