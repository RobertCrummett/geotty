SOURCE = 'src/data/ers.c'
MUTATIONS = [
    ('a zero cell size taken as a georeference',
     '    if (!(xdim > 0.0) || !(ydim > 0.0)) return;\n',
     ''),
    ('truncation not checked',
     'if (dsize >= 0 && (uint64_t)dsize < s->need) {',
     'if (0) {'),
    ('a header naming itself as its own data file accepted',
     'if (strcmp(dpath, path) == 0) {',
     'if (0) {'),
    ('byte order ignored',
     'im->swap = (v && eqi(v, "MSBFirst") && s->csize > 1);',
     'im->swap = 0;'),
    ('band names not carried out of the header',
     'im->nnames = (hd->nbandnames < s->nb) ? hd->nbandnames : s->nb;',
     'im->nnames = 0;'),
    ('a header with no CellType accepted',
     '''    v = hdr_find(hd, "RasterInfo.CellType");
    if (!v) {''',
     '''    v = hdr_find(hd, "RasterInfo.CellType");
    if (0) {'''),
    ('a header with no size accepted',
     'if (s->w <= 0 || s->h <= 0) {',
     'if (0) {'),
    ('the registration cell not walked back to the corner',
     'r->gt.a[0] = x0 - cx * xdim;',
     'r->gt.a[0] = x0;'),
]
