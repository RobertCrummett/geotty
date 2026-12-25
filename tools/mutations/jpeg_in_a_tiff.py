"""geotiff.c -- a GeoTIFF whose tiles are JPEG, and the mask beside them.

The decoder is one thing and what a TIFF does with it is another: the
tables live in a tag, the components may be luma and color differences, and
a transparency mask sits between the image and its overviews.
"""
SOURCE = 'src/data/geotiff.c'
SUITE = 'jpeg tiff'
MUTATIONS = [
    ('the tables in the tag not handed to the decoder',
     '            int rc = gty_jpeg_decode(l->jtab, l->njtab, stored, (size_t)n,',
     '            int rc = gty_jpeg_decode(NULL, 0, stored, (size_t)n,'),

    ('luma and color differences shown as red, green and blue',
     '            if (l->ycc) gty_jpeg_ycc_to_rgb(out, (size_t)l->bw * (size_t)rows);',
     '            if (0) gty_jpeg_ycc_to_rgb(out, (size_t)l->bw * (size_t)rows);'),

    ('a block that will not decode handed back as it stands',
     '''            if (rc != 0) {
                gty_log("geotiff: block %lld is not a JPEG this reads, or is "
                       "damaged -- reported as nodata", (long long)idx);
                return -1;
            }''',
     '''            if (rc != 0) {
                gty_log("geotiff: block %lld is not a JPEG this reads, or is "
                       "damaged -- reported as nodata", (long long)idx);
            }'''),

    # image, mask, overview, mask: the mask is not the end of the pyramid.
    ('the search for overviews stopping at a transparency mask',
     '        if (kind & 4) continue;',
     '        if (0) continue;'),

    ('a JPEG of floats opened and drawn as nothing',
     '        if (l->bits != 8 || l->fmt != GTY_TIFF_FMT_UINT) {',
     '        if (0) {'),

    ('a compression with a name refused by its number alone',
     '        if (name)',
     '        if (0)'),
]
