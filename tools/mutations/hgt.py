SOURCE = 'src/data/hgt.c'
SUITE = 'flat'
MUTATIONS = [
    ('the corner sample taken for the corner of the raster',
     'r->gt.a[0] = lon - d / 2;',
     'r->gt.a[0] = lon;'),
    ('the name taken for the north edge',
     'r->gt.a[3] = lat + 1 + d / 2;',
     'r->gt.a[3] = lat + d / 2;'),
    ('south read as north',
     "if (ns == 'S') *lat = -*lat;",
     ''),
    ('little-endian elevations',
     '{ GTY_CELL_I16, 1, 0, 0, 0, 0 }',
     '{ GTY_CELL_I16, 0, 0, 0, 0, 0 }'),
    ('elevations without a unit',
     '    gty_meta_unit(&r->meta, 0, "m");\n',
     '    ;\n'),
]
