"""grd.c -- the coordinate system in the .gi beside a Geosoft grid.

The failure this covers is not a crash, it is a claim: a projection name
found where there is none, or one quietly dropped where there is one.
Both leave a grid that opens, pans and reads values perfectly well, so
nothing but a check on the name itself notices.
"""
SOURCE = 'src/data/grd.c'
SUITE = 'grd'
MUTATIONS = [
    ('the companion never consulted',
     '            gi_crs(gi, gn, r->crs, sizeof r->crs);',
     ''),

    ('the count skipped, so the name starts four bytes early',
     '        for (j = i + 8; j < n && buf[j]; j++) {',
     '        for (j = i + 4; j < n && buf[j]; j++) {'),

    ('anything printable accepted, control bytes included',
     '            if (buf[j] < 0x20 || buf[j] > 0x7e) break;',
     '            if (0) break;'),

    ('a name too long for the field taken anyway, half of it',
     '''        if (j >= n || buf[j]) continue;          /* ran on, or not printable */''',
     '''        if (j >= n) continue;'''),

    # Written as a comparison that is always false rather than `if (0)`,
    # which does not compile here -- a build that fails is the compiler
    # noticing, and what wants proving is that the suite notices.
    ('an empty name recorded as a coordinate system',
     '        if (len == 0) continue;',
     '        if (len == (size_t)-1) continue;'),
]
