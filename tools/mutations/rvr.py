SOURCE = 'src/data/rvr.c'
MUTATIONS = [
    ('the magic not checked',
     'if (memcmp(hdr + H_MAGIC, RV_RVR_MAGIC, 8) != 0) {',
     'if (0) {'),
    ('a version this does not know accepted',
     'if (get_u32(hdr + H_VERSION) != RV_RVR_VERSION) {',
     'if (0) {'),
    ('an inconsistent header accepted',
     '''    if (r->width <= 0 || r->height <= 0 || r->tile_w <= 0 || r->tile_h <= 0 ||
        r->dt >= RV_DT_COUNT || nlevels < 1 || nlevels > RV_MAX_LEVELS) {''',
     '    if (0) {'),
    ('stored level dimensions not checked against derived ones',
     '''        if ((int64_t)get_u64(rec) != r->lw[i] ||
            (int64_t)get_u64(rec + 8) != r->lh[i]) {''',
     '        if (0) {'),
    ('a truncated file opened',
     'if (size >= 0 && (uint64_t)size < need) {',
     'if (0) {'),
]
