"""draw.c, vecdraw.c -- a survey's distribution is of its readings.

:hist is "the distribution of what is on screen", and on a survey drawn from
its readings it drew nothing and said nothing.  draw_histogram asked
gty_render_sample_region, which samples tiles, and a vector dataset has none:
it returned under two samples and the function left without a word.

Refusing it by name -- the way :contour and :hillshade now refuse a survey
-- was the alternative, and it would have been a false reason.  Contours
need a surface and shading needs a slope; a histogram needs values, and the
survey has 291,433 of them.  gty_render_vector_percentiles already walked
every reading in view for `a`, so the collection loop is lifted out and
serves both.

It matters most here, and auto_range's comment says why: "the one dataset
where stretching to what is on screen matters most -- one hot line otherwise
sets the range for the whole flight."  The histogram is how somebody sees
that hot line.

Measured on 22103_spec_a1.csv band 12 at 700x550: the frame with :hist on
now differs from the frame without it, and a region over part of the survey
differs from both.
"""
SOURCE = 'src/app/draw.c'
MUTATIONS = [
    ('the survey sent back to the tile sampler, which has no tiles',
     '        if (gty_raster_vector(a->raster))\n'
     '            n = gty_render_vector_sample(a->raster, x0, y0, x1, y1, s, MAXS);\n'
     '        else',
     '        if (0 && gty_raster_vector(a->raster))\n'
     '            n = gty_render_vector_sample(a->raster, x0, y0, x1, y1, s, MAXS);\n'
     '        else'),

    ('every dataset read as readings, so a grid loses its histogram',
     '        if (gty_raster_vector(a->raster))\n'
     '            n = gty_render_vector_sample(a->raster, x0, y0, x1, y1, s, MAXS);\n'
     '        else',
     '        if (1)\n'
     '            n = gty_render_vector_sample(a->raster, x0, y0, x1, y1, s, MAXS);\n'
     '        else'),

    ('the whole view counted whatever box is drawn, so a region says '
     'nothing new',
     '            n = gty_render_vector_sample(a->raster, x0, y0, x1, y1, s, MAXS);',
     '            n = gty_render_vector_sample(a->raster, -1e30, -1e30,\n'
     '                                        1e30, 1e30, s, MAXS);'),
]
