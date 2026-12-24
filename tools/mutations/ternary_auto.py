"""app.c -- `a` in a ternary stretches the picture, and the picture is three.

The ternary topic's rule is that each channel keeps its own color range,
because three counts of different minerals in different units share no
scale.  The rule was being kept by only ever measuring one of them, which
is a different thing and looks like data: on the Eagle radiometrics
`ternary on | auto 2 98` drew a survey blue and pink from corner to corner,
potassium stretched to its percentiles with thorium and uranium still at
full extent.  The picture a radiometric map is supposed to be took

    auto 2 98 | ds 2 | auto 2 98 | ds 3 | auto 2 98 | ds 1

and the PNG of that is byte-identical to what one `a` now renders.

Three separate measurements in three units is what the rule asks for, so
this is the rule being applied rather than dropped.  :range still takes the
current channel alone -- it names literal values, and a pair of numbers in
percent potassium means nothing in parts per million of thorium.

The mutations are the ways this could quietly stop being three
measurements: not reaching the branch, measuring one dataset three times,
measuring each through the wrong window, writing the answers where nothing
reads them, and forgetting what percentiles they were taken at.  The third
would survive any test asking merely whether all three ranges changed; the
fourth survived this one until it rendered a frame and looked again.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('the branch never taken, so one channel of three is stretched',
     '    if (a->ternary && a->nds > 2) { ternary_auto(a, plo, phi); return; }',
     '    if (0) { ternary_auto(a, plo, phi); return; }'),

    ('one dataset measured three times and copied into three slots',
     '        if (!gty_render_visible_percentiles(d->cache, d->raster, &v,\n'
     '                                           plo, phi, &lo, &hi))',
     '        if (!gty_render_visible_percentiles(a->cache, a->raster, &v,\n'
     '                                           plo, phi, &lo, &hi))'),

    ('each channel measured through the current one\'s window',
     '        relink(&v, a->raster, d->raster);\n'
     '        if (!gty_render_visible_percentiles(d->cache, d->raster, &v,',
     '        if (!gty_render_visible_percentiles(d->cache, d->raster, &v,'),

    ('the live channel left holding what it had before',
     '    load_dataset(a);\n'
     '    if (done == 0) {',
     '    if (done == 0) {'),

    ('the percentiles not remembered, so a bare a is 2 and 98 again',
     '        d->clip_lo = plo;\n'
     '        d->clip_hi = phi;',
     '        (void)0;'),

    (':full back to one channel, so two of three stay where they were',
     '        if (a->ternary && a->nds > 2) ternary_full(a);\n'
     '        else                          set_full_range(a);',
     '        set_full_range(a);'),
]
