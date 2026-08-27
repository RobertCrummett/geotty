"""raster.c -- a nodata value is compared as a float, because the sample is one.

Every reader hands samples over as float32, a float64 raster included, since
that is what the cache and the framebuffer hold.  So the question is always
"is this float the nodata float", and asking it in double asked about a
number that is not in the file.

It matters because nodata usually arrives as text.  GDAL writes the GeoTIFF
tag as ASCII, and data/examples/sierra/geotiffs/cba.tif -- the USGS Sierra
Bouguer gravity grid -- carries

    GDAL_NODATA = "-3.40282299999999995e+38"

which strtod turns into -3.402823e+38, while the samples hold that value
rounded to float, -3.4028230607370965e+38.  They differ in the seventh
figure, the equality never fired, and the grid opened as one flat yellow
blob on a purple ground: every real value crushed against the top of a
range whose bottom was -3.4e38, and `auto 2 98` could not rescue it because
the sentinel was most of the frame.  `:info` reported the nodata correctly
throughout, which is what made it read as a colour problem rather than a
reading one.

Found by opening every raster in data/ and reading the ranges off the
status lines.  Four of the Sierra grids showed a range starting at
-3.403e+38; nothing else in the tree did, because every other file's nodata
happens to be exactly representable -- -9999, -999999, -32767.  A dataset
whose sentinel is a round number cannot witness this at all, which is why
the second mutation below matters as much as the first.

Rounding the stored value to float is what GDAL itself does, and it cannot
lose a match the double comparison would have made: if a float sample
equals the nodata exactly as a double then the nodata is exactly a float,
and rounding it changes nothing.
"""
SOURCE = 'src/data/raster.c'
MUTATIONS = [
    ('back to the double comparison, so a text nodata never matches',
     '    return r->has_nodata && v == (float)r->nodata;',
     '    return r->has_nodata && (double)v == r->nodata;'),

    ('every reading declared nodata, which the round numbers would hide',
     '    return r->has_nodata && v == (float)r->nodata;',
     '    return r->has_nodata;'),

    ('a file that declares no nodata given one anyway',
     '    return r->has_nodata && v == (float)r->nodata;',
     '    return v == (float)r->nodata;'),

    ('NaN no longer a hole, so a tile that failed to read draws as data',
     '    if (isnan(v)) return 1;',
     '    ;'),
]
