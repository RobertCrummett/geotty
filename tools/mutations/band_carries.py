"""app.c -- what follows a band and what does not.

The datasets topic promises that colormap, contrast, band and readout mode
stay with their own dataset, and they do: a stretch set on one dataset
survives tabbing away and back exactly.  A band inside one dataset is a
different question, and the topic had not answered it.

Measured on 22103_mag_a1.gdb, 24 channels of an airborne magnetic survey:

    band 24, auto 2 98      -255.235 .. 144.607
    band 1, band 24 again   -603.446 .. 721.869   (final_mag's own full range)
    the colormap            survives the same round trip

A defensible split -- a contrast measured on a corrected field says nothing
about a raw count, and a colormap is a choice rather than a measurement --
and the remembered percentiles are what make it workable: one `:auto 5 95`
makes every channel after it a five-to-ninety-five stretch of itself, which
was checked on band 12 and gives 108.639 .. 352.089.

None of these mutations is a fix waiting to happen; they are the three ways
the split could quietly stop holding.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('the new band left at the old band\'s range',
     '        a->cache = gty_cache_create(a->raster, a->cache_bytes, a->workers);\n'
     '        set_full_range(a);',
     '        a->cache = gty_cache_create(a->raster, a->cache_bytes, a->workers);'),

    # Caught as a crash rather than a wrong answer, and that is the honest
    # description: the slot holds the cache too, and the old one has just
    # been destroyed, so leaving the slot stale leaves a freed pointer in
    # it.  Kept because the line it removes is load-bearing for two
    # reasons and the comment beside it names only one.
    ('the slot not told, which leaves a freed cache in it',
     '        set_full_range(a);\n'
     '        save_dataset(a);      /* the slot holds the new cache and range */',
     '        set_full_range(a);'),

    ('the percentiles forgotten, so a bare auto is 2 and 98 again',
     '            a->clip_lo = plo;\n'
     '            a->clip_hi = phi;',
     '            (void)plo; (void)phi;'),
]
