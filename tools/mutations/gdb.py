MUTATIONS = [
    ('the magic not checked',
     'if (memcmp(h, SC_GDB_MAGIC, 4) != 0) {',
     'if (0) {'),
    ('a file too short for a header accepted',
     'if (g->size < 124) {',
     'if (0) {'),
    ('a header with no channel capacity accepted',
     'if (g->chans_max <= 0) {',
     'if (0) {'),
    ('a database with no positions gridded anyway',
     'if (e->points < 1) {',
     'if (0) {'),
    ('every reading at one place gridded anyway',
     'if (e->xmax <= e->xmin && e->ymax <= e->ymin) {',
     'if (0) {'),
    ('the LZRW1 back-reference reads from beyond what exists',
     'if (offset == 0 || offset > made) return -1;',
     'if (offset == 0) return -1;'),
    ('a Speed copy runs past the end of the output',
     'if (length > dstcap - made) length = dstcap - made;',
     '(void)0;'),
]

# The four scans and the two filters, which were one 178-line function until
# they were given names.  What the names made checkable is the distinction
# between a window's own bytes and its overlap with the next: `n` is what was
# read, `proper` is what this window may claim, and every scan has to use the
# second or records straddling a boundary are found twice.
MUTATIONS += [
    ('a page claimed by both windows that can see it',
     'if (at < 0 || at >= w->proper) break;',
     'if (at < 0 || at >= w->n) break;'),
    ('a channel descriptor claimed by both windows',
     'if (start < 0 || start >= w->proper) continue;',
     'if (start < 0 || start >= w->n) continue;'),
    ('a line descriptor claimed by both windows',
     'for (at = 0; at < w->proper && at + DESC_SIZE <= w->n; at++) {',
     'for (at = 0; at < w->n && at + DESC_SIZE <= w->n; at++) {'),
    ('the line table not filtered to the channel table alignment',
     'if (!used[c->v[i].off % DESC_SIZE]) continue;', ''),
    ('every registry residue kept, not the dominant one',
     '''    for (i = 0; i < n; i++)
        if (v[i].off % REG_RECORD_SIZE == best) v[keep++] = v[i];
    return keep;''',
     '''    return n;'''),
]
