"""draw.c -- the stacked layers, and who wins where.

The stack's whole contract is three sentences: a hidden layer is not
drawn, a layer paints only where it has a reading, and each layer paints
through its own colors.  One mutation per sentence.
"""
SOURCE = 'src/app/draw.c'
MUTATIONS = [
    ('the rows handed back to the prose filler',
     'gty_buf_printf(out, "    %2d %c %-28s %-10s %.6g .. %.6g%s',
     'gty_buf_printf(out, "  %2d %c %-28s %-10s %.6g .. %.6g%s'),

    ('a hidden layer drawn anyway',
     '        if (!d->shown) continue;\n        relink(&v, a->raster, d->raster);',
     '        relink(&v, a->raster, d->raster);'),

    ('a layer painted where it has nothing to say',
     "                if (!(val == val)) continue;         /* nothing to say here */\n",
     ''),

    ('every layer drawn through the active colors',
     '''                gty_render_color(a->img.rgb + k * 3, d->cmap, (double)val,
                                 d->vmin, norm, d->invert, tf);''',
     '''                gty_render_color(a->img.rgb + k * 3, a->cmap, (double)val,
                                 d->vmin, norm, d->invert, tf);'''),

    # The mode that had no marker.  :layers opens the same panel without
    # entering it, and layer mode leaves an ordinary status line, so the
    # screen was identical either way while k meant two different things.
    ('layer mode left indistinguishable from the list it opens',
     '    if (a->mode == GTY_MODE_LAYER) field_add(&fs, 1, "-- LAYER --");',
     ''),

    ('and the panel not saying which of the two it is',
     '''    if (a->mode == GTY_MODE_LAYER)
        gty_buf_printf(out, "\\n  LAYER mode -- j and k carry this layer "
                            "through the stack; r leaves\\n");''',
     ''),

    # Present is not readable.  wrap_into joins a line indented two to the
    # prose around it, so without the blank line in front this arrives
    # reflowed into the footer -- "stacked -- drawn bottom to top   (:h
    # layers) LAYER mode -- j and k carry" across two ragged lines.  Right
    # in the buffer, wrong on the screen, and the suite green either way.
    # Found with a photograph; held now by an assertion.
    ('the mode line reflowed into the footer above it',
     '        gty_buf_printf(out, "\\n  LAYER mode -- j and k carry this layer "',
     '        gty_buf_printf(out, "  LAYER mode -- j and k carry this layer "'),
]
