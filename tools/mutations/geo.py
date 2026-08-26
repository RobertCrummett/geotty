"""geo.c -- geotransform, extent, coordinate formatting."""
SOURCE = 'src/geo/geo.c'
MUTATIONS = [
    ('the transform applied without its rotation terms',
     '''    *x = gt->a[0] + col * gt->a[1] + row * gt->a[2];
    *y = gt->a[3] + col * gt->a[4] + row * gt->a[5];''',
     '''    *x = gt->a[0] + col * gt->a[1];
    *y = gt->a[3] + row * gt->a[5];'''),
    ('a singular transform inverted anyway',
     'if (det == 0.0 || !isfinite(det)) return -1;',
     'if (0) return -1;'),
    ('the inverse forgets where the origin went',
     '''    inv->a[0] = -(gt->a[0] * inv->a[1] + gt->a[3] * inv->a[2]);
    inv->a[3] = -(gt->a[0] * inv->a[4] + gt->a[3] * inv->a[5]);''',
     '''    inv->a[0] = 0.0;
    inv->a[3] = 0.0;'''),
    ('pixel width taken from one term instead of the vector',
     'return hypot(gt->a[1], gt->a[4]);',
     'return gt->a[1];'),
    ('pixel height taken from one term instead of the vector',
     'return hypot(gt->a[2], gt->a[5]);',
     'return gt->a[5];'),
]
