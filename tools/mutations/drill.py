"""drill.c -- one place, every band, on a thread with a second handle."""
SOURCE = 'src/data/drill.c'
SUITE = 'looking'
MUTATIONS = [
    ('the sample beside the one asked for',
     'v = d->tile[(q->y % r->tile_h) * r->tile_w + q->x % r->tile_w];',
     'v = d->tile[(q->y % r->tile_h) * r->tile_w + (q->x + 1) % r->tile_w];'),
    ('every band read as the first',
     'gty_raster_select_band(r, band) != 0', 'gty_raster_select_band(r, 0) != 0'),
    ('a hole handed over as a number',
     'return gty_raster_is_nodata(r, v) ? (float)NAN : v;', 'return v;'),
    ('a file written again read through the old handle',
     '    return a->size == b->size && a->time == b->time &&\n'
     '           strcmp(a->path, b->path) == 0;',
     '    return strcmp(a->path, b->path) == 0;'),
    ('the same question asked again counted as a new one',
     'if (!d->asked || !same_question(&q, &d->want)) {', 'if (1) {'),
    ('a sample off the edge read',
     '''        q->x >= r->lw[q->level] || q->y >= r->lh[q->level])
        return (float)NAN;''',
     '''        0)
        return (float)NAN;'''),
    ('news that is never old',
     '        d->told = d->done;\n', ''),
]
