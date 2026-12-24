SOURCE = 'src/data/native.c'
MUTATIONS = [
    ('the magic not checked',
     'if (memcmp(hdr + H_MAGIC, GTY_NATIVE_MAGIC, 8) != 0) {',
     'if (0) {'),
    ('a version this does not know accepted',
     'if (get_u32(hdr + H_VERSION) != GTY_NATIVE_VERSION) {',
     'if (0) {'),
    ('an inconsistent header accepted',
     '''    if (r->width <= 0 || r->height <= 0 || r->tile_w <= 0 || r->tile_h <= 0 ||
        r->dt >= GTY_DT_COUNT || nlevels < 1 || nlevels > GTY_MAX_LEVELS) {''',
     '    if (0) {'),
    ('stored level dimensions not checked against derived ones',
     '''        if ((int64_t)get_u64(rec) != r->lw[i] ||
            (int64_t)get_u64(rec + 8) != r->lh[i]) {''',
     '        if (0) {'),
    ('a truncated file opened',
     'if (size >= 0 && (uint64_t)size < need) {',
     'if (0) {'),
]
