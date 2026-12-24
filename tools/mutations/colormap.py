SOURCE = 'src/render/colormap.c'
MUTATIONS = [
    ('the colormap segment never advances',
     'while (seg < def->nstops - 2 && t > def->stops[seg + 1].t) seg++;',
     '(void)0;'),
    ('the interpolation rounds down instead of to nearest',
     'return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v + 0.5);',
     'return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);',
     'moves an interpolated channel by at most one part in 255, which is '
     'below anything a picture or a person can show.  Pinning it would mean '
     'either restating the interpolation in the test or freezing the tables '
     'as golden bytes, and neither is worth what it would catch'),
    ('the last entry of the table is never reached',
     'double t = (double)i / (GTY_CMAP_SIZE - 1);',
     'double t = (double)i / GTY_CMAP_SIZE;'),
]
