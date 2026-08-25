MUTATIONS = [
    ('a NaN index reaches the colormap',
     'idx = !(t >= 0) ? 0',
     'idx = t < 0 ? 0'),
    ('the top of the range falls off the end of the table',
     ': t > SC_CMAP_SIZE - 1 ? SC_CMAP_SIZE - 1 : (int)t;',
     ': (int)t;'),
    ('nodata coloured like a value',
     'if (sc_raster_is_nodata(r, value)) {',
     'if (0) {'),
    ('inverting the colormap does nothing',
     'if (invert) idx = SC_CMAP_SIZE - 1 - idx;',
     '(void)0;'),
]
