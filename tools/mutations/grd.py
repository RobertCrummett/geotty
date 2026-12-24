SOURCE = 'src/data/grd.c'
MUTATIONS = [
    ('rows not flipped',
     'int64_t        frow = r->height - 1 - (y0 + y);',
     'int64_t        frow = y0 + y;'),
    ('the origin half a cell the wrong way',
     'r->gt.a[3] = g.y0 + ((double)g.nv - 0.5) * g.dv;',
     'r->gt.a[3] = g.y0 + ((double)g.nv + 0.5) * g.dv;'),
    ('detection does not require the payload magic',
     'if (g.compressed) return memcmp(p + HEADER, CMAGIC, 4) == 0;',
     'if (g.compressed) return 1;'),
    ('column-vector grids taken anyway',
     'if (g.kx != 1) {',
     'if (0) {'),
    ('a block that inflates short accepted',
     '''    return gty_inflate_zlib(comp + 16, len - 16, out, want) ==
           (int64_t)want ? 0 : -1;''',
     '''    gty_inflate_zlib(comp + 16, len - 16, out, want);
    return 0;'''),
    ('a truncated flat grid opened',
     '} else if (size < HEADER + g.ne * g.nv * 4) {',
     '} else if (0) {'),
    ('the block table not checked',
     '''        if (im->off[i] < HEADER + 16 + nbytes ||
            im->off[i] + 16 > (uint64_t)size ||
            im->off[i] >= im->off[i + 1]) {''',
     '        if (0) {'),
    ('scaled samples read as though they were not',
     'if (g.zbase != 0.0 || g.zmult != 1.0) {',
     'if (0) {'),
]
