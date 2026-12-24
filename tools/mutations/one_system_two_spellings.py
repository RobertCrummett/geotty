"""proj.c, buffer.c -- the same ground spelled two ways is one system.

A buffer holds one coordinate system, because every view translation and
every comparison assumes one shared ground.  It decided by comparing the
*labels*, and a label is not a system.

data/vector/area1_flight_path.prj says

    PROJCS["WGS_1984_UTM_Zone_11N", ... AUTHORITY["EPSG",32611]]

and the Geosoft grid of the same survey says "WGS 84 / UTM zone 11N".  Both
are UTM 11N on WGS 84; neither string contains the other.  So geotty refused to
draw a survey's own flight lines over its own magnetics, and said "one
system per buffer" about one system.

Found stacking the geodawn area-1 flight path over 22103_tmi_a1.grd, which
is the survey it was flown for.

Compared by what they compute now.  Two things about that are worth
keeping straight, and the first attempt got both wrong:

  - The strings are not parseable.  gty_proj_from_crs makes nothing of
    either name; the parameters are in the file -- GeoTIFF keys, the .prj's
    WKT, the binary doubles of a Geosoft .gi -- and the reader has already
    turned them into an gty_proj.  Asking the string again asks the one
    thing that does not know, which is why the fix refused the same two
    files it was written for until it asked the raster instead.

  - A file that names a system and parses nothing -- .gty -- still has to
    work, so an EPSG string is resolved as a fallback.  Neither source
    alone covers both files.

The tolerances exist because the numbers arrive as decimal text from four
kinds of file: -117.0 and -116.99999999 are the same meridian, and 1e-9
degrees is 0.1 mm of ground.  The last mutation widens one to where a real
disagreement lives, and is caught.

Units and axis direction are in the comparison on purpose: a grid in US
survey feet and the same grid in meters put a reading in two different
places, and a south-orientated Lo belt counts the other way.  Both are
mutated.
"""
SOURCE = 'src/geo/proj.c'
MUTATIONS = [
    ('an unrecognized system counted as matching any other',
     '    if (p->kind == GTY_PROJ_NONE || q->kind == GTY_PROJ_NONE) return 0;',
     '    ;'),

    ('the method ignored, so a conic matches a cylinder',
     '    if (p->kind != q->kind) return 0;',
     '    ;'),

    ('the ellipsoid ignored, so Clarke 1866 matches WGS 84',
     '    if (!near_enough(p->a, q->a, 1e-3)) return 0;\n'
     '    if (!near_enough(p->f, q->f, 1e-12)) return 0;',
     '    ;'),

    ('the central meridian ignored, so every UTM zone is one zone',
     '    if (!near_enough(p->lon0, q->lon0, 1e-9)) return 0;',
     '    ;'),

    ('the false easting ignored, so a zone-prefixed grid matches a plain one',
     '    if (!near_enough(p->x0, q->x0, 1e-3)) return 0;',
     '    ;'),

    ('the unit ignored, so survey feet match meters',
     '    if (!near_enough(p->unit > 0.0 ? p->unit : 1.0,\n'
     '                     q->unit > 0.0 ? q->unit : 1.0, 1e-12)) return 0;',
     '    ;'),

    ('the axis direction ignored, so a Lo belt matches a UTM zone',
     '    if (!p->south_orientated != !q->south_orientated) return 0;',
     '    ;'),

    ('the meridian tolerance widened to where real disagreements live',
     '    if (!near_enough(p->lon0, q->lon0, 1e-9)) return 0;',
     '    if (!near_enough(p->lon0, q->lon0, 1.0)) return 0;'),
]
