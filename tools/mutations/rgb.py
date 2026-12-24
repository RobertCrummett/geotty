"""app.c -- three bands drawn as red, green and blue.

:rgb is the ternary composite in the primaries, and with one three-band
file open it opens the file twice more and turns each copy to its band.
The parts that can go quietly wrong are the ones that still draw a picture:
the wrong colors, the wrong bands, a band stretched that should not be.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('rgb turning on the ternary basis instead',
     "        int mode = verb[0] == 'r' ? GTY_COMPOSE_RGB : GTY_COMPOSE_TERNARY;",
     "        int mode = GTY_COMPOSE_TERNARY;"),

    # One channel three times is a gray picture, not an error.
    ('every copy of the file left on its first band',
     '        snprintf(line, sizeof line, "band %d", i + 1);',
     '        snprintf(line, sizeof line, "band %d", 1);'),

    # Bytes in three bands are a picture somebody already made.
    ('a photograph stretched to what each band happens to hold',
     '    if (strcmp(a->raster->dtname, "uint8") == 0) {',
     '    if (0) {'),

    ('the file opened again each time rgb is turned on',
     '        if (want && mode == GTY_COMPOSE_RGB && a->nds == 1 &&',
     '        if (want && mode == GTY_COMPOSE_RGB && a->nds >= 1 &&'),

    ('a two-band file taken for a picture',
     '            a->raster->nbands >= 3 && rgb_from_bands(a) != 0)',
     '            a->raster->nbands >= 2 && rgb_from_bands(a) != 0)'),

    ('--rgb accepted and ignored',
     '    if (cfg->rgb     && composite_option(a, "rgb on",     "--rgb",',
     '    if (0            && composite_option(a, "rgb on",     "--rgb",'),
]
