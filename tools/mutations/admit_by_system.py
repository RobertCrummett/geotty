"""buffer.c -- the wiring that asks the file rather than the label.

gty_proj_same is one half and one_system_two_spellings.py mutates it; this is
the other half, and it is where the first attempt at the fix went wrong.

Two sources, because files say it two ways.  A reader that parsed real
parameters -- GeoTIFF keys, a .prj's WKT, the binary doubles of a Geosoft
.gi -- leaves an gty_proj in the raster.  A file that only names a system
leaves a string, and a string naming an EPSG code can still be resolved.
Neither covers both: the raster's own projection misses .gty, which names
its system and parses nothing, and gty_proj_from_crs misses the shapefile
this was written for, whose ESRI name it can make no projection of.  The
first version asked only the string and refused the very two files it was
written for.

The comparison is against the dataset that set the buffer's label, not
against ds[0]: a file with no system at all is admitted without setting
one, so the first dataset open is not always the one the buffer is named
for.

The last mutation came from buffers.py, which had it against the string
comparison this replaced.  It is here rather than there because this is
where the reasoning is now, and one property wants one mutation.

The last mutation is the one to watch.  Admitting everything makes the two
files this was written for open, the picture look right, and the rule the
buffer exists to keep disappear -- a survey in UTM 7N would compose with
one in UTM 11N and the difference between them would be arithmetic on two
unrelated grounds.  It is caught by the second half of the test, which is
there for exactly that reason.
"""
SOURCE = 'src/app/buffer.c'
MUTATIONS = [
    ('back to comparing the labels, which is what refused the flight lines',
     '    if (!crs_proj(r, &theirs)) return -1;',
     '    return -1;\n    if (!crs_proj(r, &theirs)) return -1;'),

    ("the raster's own parameters ignored, so a shapefile is unreadable again",
     '    if (r->has_proj) { *out = r->proj; return 1; }',
     '    ;',
     'Nothing in the suite reaches the difference.  The two sources agree '
     'for every file that has an EPSG code -- a GeoTIFF with GeoKey 3072 '
     'gets has_proj set *by* gty_proj_from_crs, so removing the first source '
     'changes nothing there -- and they part only for a file whose label '
     'cannot be parsed while its parameters can: an ESRI .prj name, a '
     'Geosoft .gi, a GeoTIFF that spells its projection out with no code '
     'beside it.  The suite has no such fixture.  '
     'data/vector/area1_flight_path.shp is one, and is what the fix was '
     'written for, but it lives in data/ and the suite does not read it.  '
     'Closing this needs a fixture and not a check: a GeoTIFF with '
     'ProjCoordTransGeoKey and no ProjectedCSTypeGeoKey, or the shapefile '
     'writer in test_vector.c parameterized, moved to fixtures.h and given '
     'a .prj.  Verified by hand meanwhile -- the flight path opens over its '
     'own grid and did not before -- which is a verdict that will go stale, '
     'and is named here so that it does so visibly.'),

    ('the string never resolved, so a file that only names a code is refused',
     '    return gty_proj_from_crs(out, r->crs) == 0 && out->kind != GTY_PROJ_NONE;',
     '    return 0;'),

    ('everything admitted, so one buffer holds two grounds',
     '    if (strcmp(a->crs, crs) == 0) return 0;',
     '    return 0;'),
]
