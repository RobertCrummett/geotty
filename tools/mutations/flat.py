SOURCE = 'src/data/flat.c'
MUTATIONS = [
    ('byte order ignored',
     'im->swap       = f && im->size > 1 && g->big_endian == little;',
     'im->swap       = 0;'),
    ('pixel interleave taken for band sequential',
     'g->col  = il == GTY_BIP ? size * nb : size;',
     'g->col  = size;'),
    ('a short file drawn as one with a hole in it',
     'if (hi > have) {',
     'if (0) {'),
    ('an array that starts before the file accepted',
     'return *lo < 0 ? -1 : 0;',
     'return 0;'),
    ('nodata asked of the scaled value',
     'if (r->has_nodata && (float)v == (float)r->nodata) return (float)NAN;\n'
     '        v = v * r->scale + r->offset;',
     'v = v * r->scale + r->offset;\n'
     '        if (r->has_nodata && (float)v == (float)r->nodata) '
     'return (float)NAN;'),
    ('the scale of one band kept for the next',
     '    if (im->scale) {\n        r->scale  = im->scale[band][0];',
     '    if (im->scale && !r->scaled) {\n'
     '        r->scale  = im->scale[band][0];'),
    ('a sixteenth digit taken on the quick path',
     'digits < 15',
     'digits < 19'),
    ('the last number lost when no newline follows it',
     '(i < len || (!len && k))',
     '(i < len)'),
    ('an Esri name believed whatever its numbers say',
     ' || !gty_proj_same(p, &q)',
     ''),
    ('the southern false northing of a .prj not noticed',
     'shift != 0.0 ? -fabs(zone) : zone',
     'zone'),
]
