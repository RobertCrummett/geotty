"""shp.c -- the shapefile and the .dbf table beside it.

A binary format read by offset, which is the kind that fails quietly: a field
taken from the wrong place is still a number, and a survey colored by the
wrong column still draws.  Every offset and every loop bound is moved here.
"""
SOURCE = 'src/data/shp.c'
SUITE = 'vector'
MUTATIONS = [
    # The table's own length against the file's.  Without it the geometry
    # is whole, the counts are right, :info is word for word the same, and
    # only the color range moves -- which is the last thing a reader would
    # think to distrust.
    ('a table shorter than its header says read without a word',
     '    if ((int64_t)d->hlen + (int64_t)d->nrec * d->rlen > d->size + 1)',
     '    if (0)'),

    # The header carries the file's length, and a file shorter than it says
    # is one that stopped arriving.  Without the comparison the shapes past
    # the cut are simply absent and nothing says so, which reads as a survey
    # that stopped early rather than a transfer that did.
    ('a file shorter than its header says read without a word',
     '        if (said > size)',
     '        if (0)'),

    # The allocation pass believes only points that are in the file.  A
    # record declaring two billion in a two-hundred-byte file used to be
    # counted at face value and died asking the allocator for gigabytes.
    ('declared points counted unseen',
     '''            if (n > 0 && nparts > 0 &&
                body + 44 + 4 * (int64_t)nparts + 16 * (int64_t)n <= size) {''',
     '''            if (n > 0 && nparts > 0) {'''),

    # The geometry.
    ('x and y read the wrong way round',
     '''            for (k = 0; k < n; k++) {
                v->x[pi] = led(buf + pts + 16 * k);
                v->y[pi] = led(buf + pts + 16 * k + 8);
                pi++;
            }
            /* Parts are the rings or the segments of one shape, and they are''',
     '''            for (k = 0; k < n; k++) {
                v->y[pi] = led(buf + pts + 16 * k);
                v->x[pi] = led(buf + pts + 16 * k + 8);
                pi++;
            }
            /* Parts are the rings or the segments of one shape, and they are'''),
    ('the point array found before the part list rather than after it',
     'int64_t pts = plist + 4 * (int64_t)nparts;',
     'int64_t pts = plist;'),
    ('the record header taken as four bytes rather than eight',
     '        int64_t body = at + 8;\n        int32_t type;\n        int64_t start = pi, feat = nfeat;',
     '        int64_t body = at + 4;\n        int32_t type;\n        int64_t start = pi, feat = nfeat;'),
    ('the content length read little-endian, as the records are',
     '''    for (at = 100; at + 8 <= size; rec++) {
        int32_t clen = be32(buf + at + 4);''',
     '''    for (at = 100; at + 8 <= size; rec++) {
        int32_t clen = le32(buf + at + 4);'''),
    ('polylines drawn as loose points',
     '                paths = 1;',
     ''''''),

    # The table.
    ('the dbf record length ignored, so every row is the first',
     'at = (int64_t)d->hlen + (int64_t)rec * d->rlen + d->f[fi].off;',
     'at = (int64_t)d->hlen + d->f[fi].off;'),
    ('the dbf field offset ignored, so every field is the first',
     'at = (int64_t)d->hlen + (int64_t)rec * d->rlen + d->f[fi].off;',
     'at = (int64_t)d->hlen + (int64_t)rec * d->rlen;'),
    ('the deletion flag byte not counted, so every field is off by one',
     '    int off = 1, p;',
     '    int off = 0, p;'),
    # Not "start at zero": that reads the file header as a descriptor whose
    # type byte is the high half of the record length, which is never 'N' in
    # a real table, so it adds no field and shifts no offset.  A no-op is not
    # a mutation.  Thirty-one strides is, and it misaligns every descriptor
    # after the first.
    ('the field descriptors a byte short of their stride',
     'for (p = 32; p + 32 <= d->hlen && d->raw[p] != 0x0d; p += 32) {',
     'for (p = 32; p + 32 <= d->hlen && d->raw[p] != 0x0d; p += 31) {'),
    ('a shape attribute given only to its first point',
     '''                for (k = start; k < pi; k++)
                    v->val[(size_t)i * (size_t)npts + (size_t)k] = val;''',
     '''                v->val[(size_t)i * (size_t)npts + (size_t)start] = val;'''),

    # What it refuses.
    ('the magic number not checked',
     'return n >= 32 && be32(m) == SHP_MAGIC && le32(m + 28) == 1000;',
     'return n >= 32;'),
    ('a system nobody registered left without its name',
     'v->crs, (int)sizeof v->crs) == 0;',
     'v->crs, 1) == 0;'),
    ('the parameters of a .prj not used',
     'v->has_proj = gty_proj_from_wkt_horizontal(',
     'v->has_proj = 0 && gty_proj_from_wkt_horizontal('),

    # What the format says besides positions and numbers.
    ('Latin-1 cut for unfinished UTF-8',
     'if (i + need > n && !full) return 0;',
     ''),
    ("the header's code page put before the .cpg",
     'if (key[0]) {\n        d->enc',
     'if (key[0] && !id) {\n        d->enc'),
    ('a word given to the first part of a shape',
     'for (k = feat; k < nfeat; k++)\n                        gty_vector_say',
     'for (k = 0; k < 1; k++)\n                        gty_vector_say'),
    ('a date of noughts given as a date',
     'if (memcmp(p, "00000000", 8) == 0) return 0;',
     ''),
    ('a logical nobody answered given as an answer',
     "*p == '?' || ",
     ''),
    ("the table's date a century out",
     '1900 + d->raw[1]',
     '2000 + d->raw[1]'),
    ('the name said where the table has it',
     'if (gty_text_is_name(d.w[i].name) != !pass ||',
     'if (pass ||'),
    ('letters of an unknown code page guessed at',
     "if (c >= 0x80 && enc == UNKNOWN) c = '?';\n        else if",
     'if'),
]
