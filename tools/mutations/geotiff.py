SOURCE = 'src/data/geotiff.c'
SUITE = 'tiff'
MUTATIONS = [
    ('a center taken for a corner, half a sample out',
     'if (gk_short(&g, 1025, &type) == 0 && type == 2) {', 'if (0) {'),
    ('a petapixel side accepted',
     '''    if (l->w <= 0 || l->h <= 0 ||
        l->w > ((int64_t)1 << 40) || l->h > ((int64_t)1 << 40)) {''',
     '''    if (l->w <= 0 || l->h <= 0) {'''),
    ('a block grid past any table accepted',
     '''    if (per < 1 || l->nby > ((int64_t)1 << 20) / per ||
        l->nbx > ((int64_t)1 << 20) / (l->nby * per)) {''',
     '''    if (0) {'''),
    ('strips not clipped at the bottom',
     '''    if (!l->tiled) {                    /* strips are clipped, tiles padded */
        if ((by + 1) * l->bh > l->h) h = l->h - by * l->bh;
    }''',
     '    /* clipping removed */'),
    ('strip rows not clipped when gathering',
     'if (!l->tiled && (by + 1) * l->bh > l->h) rows = l->h - by * l->bh;',
     '/* clipping removed */'),
    ('truncation not checked',
     'if (size >= 0 && worst > (uint64_t)size) {',
     'if (0) {'),
    ('short block list accepted',
     'if ((int64_t)gty_tiff_count(d, otag) < n) {',
     'if (0) {'),
    ('unsupported compression accepted',
     '''if (comp != 1 && comp != 5 && comp != 7 && comp != 8 && comp != 32946 &&
        comp != 32773 && comp != COMP_LERC && comp != COMP_ZSTD) {''',
     'if (0) {'),
    ('samples of differing width accepted',
     'if ((int)bps[k] != l->bits) {',
     'if (0) {'),
    ('an odd sample width accepted',
     '''(l->bits < 1 || l->bits > 32 || l->fmt == GTY_TIFF_FMT_INT ||
         l->predictor != 1)) {''',
     '0) {'),
    ('an unknown sample format accepted',
     '''    if (l->fmt != GTY_TIFF_FMT_UINT && l->fmt != GTY_TIFF_FMT_INT &&
        l->fmt != GTY_TIFF_FMT_FLOAT) {''',
     '    if (0) {'),
    ('a bad predictor accepted',
     'if (l->predictor != 1 && l->predictor != 2 && l->predictor != 3) {',
     'if (0) {'),
    ('rows per strip ignored',
     '''        if (gty_tiff_uint(t, d, GTY_TIFF_RowsPerStrip, &u) != 0 || u == 0)
            u = (uint64_t)l->h;       /* the default is one strip */''',
     '        u = (uint64_t)l->h;'),
]
