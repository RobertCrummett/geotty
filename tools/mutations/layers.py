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

    # The mode that had no marker.  :layers opens the same panel without
    # entering it, and layer mode leaves an ordinary status line, so the
    # screen was identical either way while k meant two different things.
    ('layer mode left indistinguishable from the list it opens',
     '    if (a->mode == SC_MODE_LAYER) field_add(&fs, 1, "-- LAYER --");',
     ''),

    ('and the panel not saying which of the two it is',
     '''        if (a->mode == SC_MODE_LAYER)
            sc_buf_printf(&raw, "  LAYER mode: j lowers, k raises, a count "
                                "travels, r or Escape leaves\\n");''',
     ''),
]
