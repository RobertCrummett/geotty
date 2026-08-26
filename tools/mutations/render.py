SOURCE = 'src/render/render.c'
MUTATIONS = [
    ('a NaN index reaches the colormap',
     'idx = !(t >= 0) ? 0',
     'idx = t < 0 ? 0'),
    # The extra context line keeps this off the histogram bin in
    # sc_render_tf_equal, which spells the same clamp with `b =`.
    ('the top of the range falls off the end of the table',
     '''    int    idx = !(t >= 0) ? 0
               : t > SC_CMAP_SIZE - 1 ? SC_CMAP_SIZE - 1 : (int)t;''',
     '''    int    idx = !(t >= 0) ? 0
               : (int)t;'''),
    ('nodata coloured like a value',
     'if (sc_raster_is_nodata(r, value)) {',
     'if (0) {'),
    ('inverting the colormap does nothing',
     'if (invert) idx = SC_CMAP_SIZE - 1 - idx;',
     '(void)0;'),
]
