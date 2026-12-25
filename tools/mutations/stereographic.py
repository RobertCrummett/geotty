SOURCE = 'src/geo/proj.c'
MUTATIONS = [
    # What it did until 24 December 2026.
    ('every center taken for a pole',
     'return fabs(p->lat0) > 89.9999;', 'return 1;'),
    ('the true parallel left where GDAL writes it, as a center',
     'if ((flags & 4) && p->lat0 != 0.0', 'if (0 && p->lat0 != 0.0'),
    ('the south pole of a .prj taken for the north',
     'if (flags & 16) p->lat0 = -90.0;', 'if (flags & 16) p->lat0 = 90.0;'),
    ('the far side of the earth divided by nearly nothing',
     'cos(chi1) * cos(chi) * cos(dlon);\n\n    if (b < 1e-10)',
     'cos(chi1) * cos(chi) * cos(dlon);\n\n    if (0)'),
]
