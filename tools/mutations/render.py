SOURCE = 'src/render/render.c'
MUTATIONS = [
    # The fixed grid, back.  sample_rect walked 128x128 whatever the
    # rectangle was, so a box smaller than that read every cell many
    # times over: a 20x12 selection of 240 samples reported n=16384,
    # sixty-eight visits to each cell and sixty-eight times the size the
    # same status line printed beside it.  The region topic says the
    # count "is never more than the size beside it".
    ('a box counted on a fixed grid rather than in readings',
     '    nx = (int)ceil(x1 - x0);',
     '    nx = 128;'),

    ('the same in the other direction',
     '    ny = (int)ceil(y1 - y0);',
     '    ny = 128;'),

    # And the cap removed, which is the opposite failure: a selection
    # covering a whole survey read every sample of it, on every frame of
    # a drag.
    ('the cap on how much a box reads, gone',
     '    if (nx > 128) nx = 128;',
     '    if (nx > 128) nx = nx;'),

    ('a NaN index reaches the colormap',
     'idx = !(t >= 0) ? 0',
     'idx = t < 0 ? 0'),
    # The extra context line keeps this off the histogram bin in
    # gty_render_tf_equal, which spells the same clamp with `b =`.
    ('the top of the range falls off the end of the table',
     '''    int    idx = !(t >= 0) ? 0
               : t > GTY_CMAP_SIZE - 1 ? GTY_CMAP_SIZE - 1 : (int)t;''',
     '''    int    idx = !(t >= 0) ? 0
               : (int)t;'''),
    ('nodata colored like a value',
     'if (gty_raster_is_nodata(r, value)) {',
     'if (0) {'),
    ('inverting the colormap does nothing',
     'if (invert) idx = GTY_CMAP_SIZE - 1 - idx;',
     '(void)0;'),
]
