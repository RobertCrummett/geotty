"""raster.c -- a scaled sample is not asked whether it is the nodata number.

The reader made that test on the stored value before it scaled it.  Asked
again afterwards, a real value that lands on the number is a hole: a stored
1000 in a Sentinel-2 band is a reflectance of exactly 0, and 0 is that
file's nodata.
"""
SOURCE = 'src/data/raster.c'
MUTATIONS = [
    ('a real value that lands on the nodata number called missing',
     '    if (r->scaled) return 0;',
     '    if (0) return 0;'),
]
