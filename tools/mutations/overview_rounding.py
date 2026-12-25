"""geotiff.c -- an overview half the size, whichever way the half rounded.

geotty derives level sizes rounding up; GDAL's COG driver writes them rounding
down.  Matching exactly dropped four of a NAIP photograph's six levels and
the whole picture took 24 seconds from the 5035-wide one.  A level short by
one sample is used; a level long by one is nobody's and is not.
"""
SOURCE = 'src/data/geotiff.c'
SUITE = 'tiff'
RULE = 'return l->w <= w && l->w >= w - 1 && l->h <= h && l->h >= h - 1;'
MUTATIONS = [
    ('an overview rounded down refused, as it was',
     RULE, 'return l->w == w && l->h == h;'),

    ('a level longer than half taken as the overview',
     RULE, """return l->w <= w + 1 && l->w >= w - 1 &&
           l->h <= h + 1 && l->h >= h - 1;"""),

    ('only the width checked',
     RULE, 'return l->w <= w && l->w >= w - 1;'),
]
