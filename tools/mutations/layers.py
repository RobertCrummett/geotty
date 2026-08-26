"""draw.c -- the stacked layers, and who wins where.

The stack's whole contract is three sentences: a hidden layer is not
drawn, a layer paints only where it has a reading, and each layer paints
through its own colours.  One mutation per sentence.
"""
SOURCE = 'src/app/draw.c'
MUTATIONS = [
    ('the rows handed back to the prose filler',
     'sc_buf_printf(&raw, "    %2d %c %-28s %-10s %.6g .. %.6g%s',
     'sc_buf_printf(&raw, "  %2d %c %-28s %-10s %.6g .. %.6g%s'),

    ('a hidden layer drawn anyway',
     '        if (!d->shown) continue;\n        relink(&v, a->raster, d->raster);',
     '        relink(&v, a->raster, d->raster);'),

    ('a layer painted where it has nothing to say',
     "                if (!(val == val)) continue;         /* nothing to say here */\n",
     ''),

    ('every layer drawn through the active colours',
     '''                sc_render_colour(a->img.rgb + k * 3, d->cmap, (double)val,
                                 d->vmin, norm, d->invert, tf);''',
     '''                sc_render_colour(a->img.rgb + k * 3, a->cmap, (double)val,
                                 d->vmin, norm, d->invert, tf);'''),
]
