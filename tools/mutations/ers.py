SOURCE = 'src/data/ers.c'
MUTATIONS = [
    ('a zero cell size taken as a georeference',
     '    if (!(xdim > 0.0) || !(ydim > 0.0)) return;\n',
     ''),
    ('a header naming itself as its own data file accepted',
     'if (strcmp(dpath, path) == 0) {',
     'if (0) {'),
    ('byte order ignored',
     'g->big_endian = v && eqi(v, "MSBFirst");',
     'g->big_endian = 0;'),
    ('band names not carried out of the header',
     'for (i = 0; i < hd->nbandnames; i++)',
     'for (i = 0; i < 0; i++)'),
    ('a header with no CellType accepted',
     '''    if (!v) {
        seterr(err, errsz,
               "%s: an ERS header with no RasterInfo.CellType''',
     '''    if (!v) v = "IEEE4ByteReal";
    if (0) {
        seterr(err, errsz,
               "%s: an ERS header with no RasterInfo.CellType'''),
    ('a header with no size accepted',
     'if (*w <= 0 || *h <= 0) {',
     'if (0) {'),
    ('the registration cell not walked back to the corner',
     'r->gt.a[0] = x0 - cx * xdim;',
     'r->gt.a[0] = x0;'),
]
