"""geotiff.c -- an overview half the size, whichever way the half rounded.

geotty derives level sizes rounding up; GDAL's COG driver writes them rounding
down.  Matching exactly dropped four of a NAIP photograph's six levels and
the whole picture took 24 seconds from the 5035-wide one.  A level short by
one sample is used; a level long by one is nobody's and is not.
"""
SOURCE = 'src/data/geotiff.c'
MUTATIONS = [
    ('an overview rounded down refused, as it was',
     '''        if (im->lv[i].w > r->lw[i] || im->lv[i].w < r->lw[i] - 1 ||
            im->lv[i].h > r->lh[i] || im->lv[i].h < r->lh[i] - 1) {''',
     '''        if (im->lv[i].w > r->lw[i] || im->lv[i].w < r->lw[i] ||
            im->lv[i].h > r->lh[i] || im->lv[i].h < r->lh[i]) {'''),

    ('a level longer than half taken as the overview',
     '''        if (im->lv[i].w > r->lw[i] || im->lv[i].w < r->lw[i] - 1 ||
            im->lv[i].h > r->lh[i] || im->lv[i].h < r->lh[i] - 1) {''',
     '''        if (im->lv[i].w > r->lw[i] + 1 || im->lv[i].w < r->lw[i] - 1 ||
            im->lv[i].h > r->lh[i] + 1 || im->lv[i].h < r->lh[i] - 1) {'''),

    ('only the width checked',
     '''        if (im->lv[i].w > r->lw[i] || im->lv[i].w < r->lw[i] - 1 ||
            im->lv[i].h > r->lh[i] || im->lv[i].h < r->lh[i] - 1) {''',
     '''        if (im->lv[i].w > r->lw[i] || im->lv[i].w < r->lw[i] - 1) {'''),
]
