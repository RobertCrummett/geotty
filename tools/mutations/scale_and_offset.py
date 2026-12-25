r"""geotiff.c -- a stored number, and what the file says it means.

GDAL keeps a band's scale and offset in tag 42112, and a satellite band or
anything made from netCDF is a count until they are applied.  The order is
the part to get wrong: nodata is written in stored units and is tested
first.
"""
SOURCE = 'src/data/geotiff.c'
SUITE = 'tiff'
MUTATIONS = [
    # Sentinel-2: nodata 0, offset -0.1.  A stored 1000 is a reflectance of
    # exactly zero and a stored 0 is a hole; the other order swaps them.
    ('nodata looked for after the scale, in the wrong units',
     '''            if (r->has_nodata && v == nd) dst[i] = (float)NAN;
            else dst[i] = (float)((double)v * r->scale + r->offset);''',
     '''            dst[i] = (float)((double)v * r->scale + r->offset);
            if (r->has_nodata && dst[i] == nd) dst[i] = (float)NAN;'''),

    ('the offset left off',
     '            else dst[i] = (float)((double)v * r->scale + r->offset);',
     '            else dst[i] = (float)((double)v * r->scale);'),

    ('every band given the first band\'s scale',
     '    r->scale = im->scale[im->band];',
     '    r->scale = im->scale[0];'),

    ('the scale not following the band',
     '''    im->band = band;
    band_scaling(r);''',
     '''    im->band = band;'''),

    # Zero would flatten the band to its offset and say nothing.
    ('a scale of zero taken at its word',
     '                else if (num != 0.0) im->scale[b] = num;',
     '                else im->scale[b] = num;'),

    # The role is what says which number it is; an offset read as a scale
    # is a band multiplied by -0.1.
    ('an offset read as a scale',
     "                if (role[0] == 'o') im->offset[b] = num;",
     "                if (role[0] == 'x') im->offset[b] = num;"),
]
