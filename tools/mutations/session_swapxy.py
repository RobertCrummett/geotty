"""session.c -- a survey put right has to stay right.

Everything else a session writes can be recovered from the file if the line
goes missing: a colormap has a default, a range can be re-measured, a view
can be re-fitted.  The swap cannot.  The file cannot say which of its two
columns is east -- that is the whole reason :swapxy exists -- so a session
that omits it restores a survey lying on its side, faithfully and with no
sign that anything was dropped.

The first mutation is that omission.  The second writes it after the view,
which is subtler and worse: :swapxy re-derives the raster's width, height and
geotransform from the transposed extent, so a center written for the swapped
survey and replayed against the unswapped one lands somewhere else entirely
and the session still loads without complaint.
"""
SOURCE = 'src/app/session.c'
MUTATIONS = [
    ('the swap not written, so the survey comes back on its side',
     '''        if (gty_raster_vector(d->raster) &&
            gty_raster_vector(d->raster)->swapped)
            gty_buf_printf(out, "swapxy\\n");''',
     '''        if (0 && gty_raster_vector(d->raster) &&
            gty_raster_vector(d->raster)->swapped)
            gty_buf_printf(out, "swapxy\\n");'''),

    ('written for every survey, swapped or not',
     '''        if (gty_raster_vector(d->raster) &&
            gty_raster_vector(d->raster)->swapped)''',
     '''        if (gty_raster_vector(d->raster))'''),
]
