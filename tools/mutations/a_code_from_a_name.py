"""proj.c -- the EPSG code for a system a file named in words.

--print crs hands this to cs2cs, so a near miss must be 0 rather than a
code: a code that is nearly right is a position on the wrong ground, said
with a number's confidence.
"""
SOURCE = 'src/geo/proj.c'
MUTATIONS = [
    ('north and south exchanged',
     "        return (hemi == 'N' ? 32600 : 32700) + zone;",
     "        return (hemi == 'N' ? 32700 : 32600) + zone;"),
    ('a zone past sixty accepted',
     "        zone >= 1 && zone <= 60 && (hemi == 'N' || hemi == 'S'))",
     "        zone >= 1 && (hemi == 'N' || hemi == 'S'))"),
    ('text after the hemisphere ignored',
     '    if (sscanf(name, "WGS 84 / UTM zone %d%c%c", &zone, &hemi, &tail) == 2 &&',
     '    if (sscanf(name, "WGS 84 / UTM zone %d%c%c", &zone, &hemi, &tail) >= 2 &&'),
    ('the front of a name taken for the whole of it',
     '        if (strcmp(GTY_EPSG[i].name, name) == 0) return GTY_EPSG[i].epsg;',
     '        if (strncmp(GTY_EPSG[i].name, name, strlen(name)) == 0) return GTY_EPSG[i].epsg;'),
]
