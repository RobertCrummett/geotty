"""app.c -- noticing that a file on disk is not the file on screen."""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('a changed file never reloaded',
     'if (sz == d->loaded_size && tm == d->loaded_time) continue;',
     'if (1) continue;'),
    ('reloaded the instant it differs, half-written or not',
     '''        if (sz != d->seen_size || tm != d->seen_time) {
            d->seen_size = sz;                 /* still moving; let it stop */
            d->seen_time = tm;
            continue;
        }''',
     '        (void)0;'),
    ('a file that will not open replaces the one that did',
     '''        status(a, "%s changed and will not open -- %s", old->name,
               err[0] ? err : "showing what was read before");
        gty_log("reload: %s: %s", old->path, err);
        return -1;''',
     '''        status(a, "%s changed and will not open -- %s", old->name,
               err[0] ? err : "showing what was read before");
        gty_raster_close(old);
        d->raster = NULL;
        return -1;'''),
    ('a missing file said about twice a second',
     'if (!d->gone_said) {',
     'if (1) {'),
    ('the stamp not recorded, so a broken file is retried for ever',
     '''        d->loaded_size = sz;
        d->loaded_time = tm;''',
     '        (void)0;'),
    ('the cache kept pointing at the raster that was closed',
     '''    gty_cache_destroy(d->cache);
    d->cache  = gty_cache_create(fresh, a->cache_bytes, a->workers);''',
     '    (void)0;'),
]
