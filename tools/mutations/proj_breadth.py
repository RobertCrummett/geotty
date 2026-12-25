"""proj.c -- the systems a viewer can place, and the ways that goes wrong.

A projection is the kind of code that runs, produces numbers, and is wrong
by a hundred meters in a way nobody sees.  Every mutation below produces a
coordinate: none of them crashes, none of them returns an error, and each
one would be believed.  That is why the reference table exists and why it
holds every method to PROJ at points spread across its own area of use.

The first is not hypothetical.  It is the bug this found: every system in
the table the program began with has its latitude of origin at the equator
-- UTM and all its national cousins do -- so the missing meridian arc was
exactly zero everywhere it had ever been tested.  The British National Grid
has lat0 = 49 and was out by 5,427,096 m, which is to say the whole of it
was in the North Sea.
"""
SOURCE = 'src/geo/proj.c'
MUTATIONS = [
    ('the transverse Mercator measured from the equator again',
     '    M = meridian_arc(phi, p->a, e2) - meridian_arc(p->lat0 * DEG2RAD, p->a, e2);',
     '    M = meridian_arc(phi, p->a, e2);'),

    ('and its inverse, which would then disagree with its own forward',
     '    M = meridian_arc(p->lat0 * DEG2RAD, p->a, e2) + (y - p->y0) / p->k0;',
     '    M = (y - p->y0) / p->k0;'),

    ('a Lambert with one standard parallel read as having two',
     '        if (p->lat2 == 0.0 || fabs(p->lat1 - p->lat2) < 1e-9) {\n'
     '            k->n = sin(phi1);',
     '        if (fabs(p->lat1 - p->lat2) < 1e-9) {\n'
     '            k->n = sin(phi1);'),

    ('the scale factor on a 1SP Lambert dropped',
     '        k->rho0 = p->a * p->k0 * k->big_f * pow(t0, k->n);',
     '        k->rho0 = p->a * k->big_f * pow(t0, k->n);'),

    ('the south polar aspect not mirrored, so Antarctica comes out inverted',
     '    double s = p->lat0 >= 0.0 ? 1.0 : -1.0;\n'
     '    double dlon = s * (lon - p->lon0);',
     '    double s = 1.0;\n'
     '    double dlon = s * (lon - p->lon0);'),

    # Written, run, and found NOT CAUGHT: every oblique Mercator in the
    # reference table was the first variant, so the branch was never taken
    # and the mutation had nothing to change.  The Borneo grids were added
    # for it -- the second variant, and two of the three gridded in chains
    # and in feet, which nothing else here is.
    ('the oblique Mercator variant ignored, which is a constant offset',
     '        if (p->center_offset) u -= (p->lat0 < 0.0 ? -k.uc : k.uc);',
     '        if (0) u -= (p->lat0 < 0.0 ? -k.uc : k.uc);'),

    ('a grid in survey feet read as though it were meters',
     '    *x *= u;\n'
     '    *y *= u;',
     '    *x *= 1.0;\n'
     '    *y *= 1.0;'),

    ('axes that run west and south taken as running east and north',
     '    if (p->south_orientated) { *x = -*x; *y = -*y; }\n'
     '    *x /= u;',
     '    *x /= u;'),

    ('a WKT false easting in feet taken as meters',
     '    if (wkt_param(wkt, "false_easting", &v))  p->x0 = v * unit;',
     '    if (wkt_param(wkt, "false_easting", &v))  p->x0 = v;'),

    ('a WKT with a method and no parameters believed anyway',
     '    if (!wkt_find(wkt, "PARAMETER")) return -1;',
     '    if (0) return -1;'),

    ('any AUTHORITY in a WKT believed, not the outermost one',
     '            last = (int)strtol(val, NULL, 10);',
     '            if (!last) last = (int)strtol(val, NULL, 10);',
     'WKT hangs an AUTHORITY off nearly every part -- the spheroid, the '
     'datum, the prime meridian, each unit -- and taking the first would '
     'take the spheroid.  Not caught, because no fixture in the suite has '
     'an inner authority code that is also a projected system in epsg.h, '
     'which is what it would take to tell the two apart.  Naming it here '
     'rather than writing a fixture whose only purpose is to collide: the '
     'guard is cheap, correct by construction, and the collision is a '
     'matter of which numbers EPSG happened to assign.'),
    ('the code of the degrees underneath taken for the grid built on them',
     '(p->kind != GTY_PROJ_LATLON || !wkt_find(wkt, "PROJCS"))',
     '1'),
    ("the unit of heights taken for the grid's",
     'while ((q = wkt_find(q, "UNIT")) != NULL && q < up)',
     'while ((q = wkt_find(q, "UNIT")) != NULL)'),
    ("the code of the heights taken for the system's",
     'while ((q = wkt_find(q, "AUTHORITY")) != NULL && q < up) {',
     'while ((q = wkt_find(q, "AUTHORITY")) != NULL) {'),
]
