SOURCE = 'src/ui/view.c'
MUTATIONS = [
    ('fit takes the smaller scale, so the dataset overflows the window',
     '''    sx = (double)rw / v->w;
    sy = (double)rh / (v->h * (v->par > 0.0 ? v->par : 1.0));
    v->scale = GTY_MAX(sx, sy);''',
     '''    sx = (double)rw / v->w;
    sy = (double)rh / (v->h * (v->par > 0.0 ? v->par : 1.0));
    v->scale = GTY_MIN(sx, sy);'''),
    ('fit ignores the pixel aspect',
     'sy = (double)rh / (v->h * (v->par > 0.0 ? v->par : 1.0));',
     'sy = (double)rh / v->h;'),
    ('framing a region does not center on it',
     'v->cx = (x0 + x1) * 0.5;',
     'v->cx = x0;'),
    ('a resample rescales by the height instead of the width',
     'v->scale *= (double)v->w / (double)w;',
     'v->scale *= (double)v->h / (double)h;'),
    ('the y scale forgets the pixel aspect',
     'return v->scale * (v->par > 0.0 ? v->par : 1.0);',
     'return v->scale;'),
    ('the level chosen is one coarser than the scale allows',
     'level = (int)floor(log2(s));',
     'level = (int)floor(log2(s)) + 1;'),
    ('the level follows the coarser axis instead of the finer one',
     'double s = GTY_MIN(v->scale, gty_view_scale_y(v));',
     'double s = GTY_MAX(v->scale, gty_view_scale_y(v));'),
]
