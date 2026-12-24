"""app.c -- :band, and what it says it landed on."""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('the band not named even when the file names it',
     '''            if (nm && *nm)
                status(a, "band %d of %d, %s", want, a->raster->nbands, nm);
            else''',
     '''            if (0)
                status(a, "band %d of %d, %s", want, a->raster->nbands, nm);
            else'''),
    ('next does not wrap at the last band',
     'want = (a->raster->band + 1) % a->raster->nbands + 1;',
     'want = a->raster->band + 2;'),
    ('previous goes the same way as next',
     '''            want = (a->raster->band + a->raster->nbands - 1)
                       % a->raster->nbands + 1;''',
     '''            want = (a->raster->band + 1) % a->raster->nbands + 1;'''),
    # Both halves, or it is not "kept": dropping the destroy alone still
    # builds a fresh cache three lines later and only leaks the old one.
    ('the cache kept across a band change',
     '''        gty_cache_destroy(a->cache);
        a->cache = NULL;
        if (gty_raster_select_band(a->raster, want - 1) != 0) {
            status(a, "cannot select band %d", want);
            a->cache = gty_cache_create(a->raster, a->cache_bytes, a->workers);
            return -1;
        }
        a->cache = gty_cache_create(a->raster, a->cache_bytes, a->workers);''',
     '''        if (gty_raster_select_band(a->raster, want - 1) != 0) {
            status(a, "cannot select band %d", want);
            return -1;
        }'''),
]
