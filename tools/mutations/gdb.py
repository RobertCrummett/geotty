SOURCE = 'src/data/gdb.c'
SUITE = 'gdb'
MUTATIONS = [
    ('a block whose header will not parse counted as absent',
     '''                if (memcmp(buf + data + 8, SPEED_MAGIC, 4) != 0 &&
                    memcmp(buf + data + 8, SPEED_STORED, 4) != 0) {
                    g->unreadable++;
                    return;
                }''',
     '''                if (memcmp(buf + data + 8, SPEED_MAGIC, 4) != 0 &&
                    memcmp(buf + data + 8, SPEED_STORED, 4) != 0) {
                    return;
                }'''),

    ('a payload that will not decompress read as data anyway',
     '            if (made < need) { free(comp); free(raw); return NULL; }',
     '            if (0) { free(comp); free(raw); return NULL; }'),

    ('the magic not checked',
     'if (memcmp(h, GTY_GDB_MAGIC, 4) != 0) {',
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
# they were given names.  All five below survive, and none of them is a gap.
#
# Measured on the only real .gdb this project has -- data/geodawn, 635 MB,
# 605 scan windows, so the overlap logic runs 604 times.  Each mutation was
# applied to that file and the rendered PNG and `--print info` compared, and
# the guards were instrumented to count how often they fire:
#
#   guard                     fires on 635 MB       output changes
#   page overlap              11 times              no
#   channel overlap           never                 no
#   line overlap              never (0 of 280)      no
#   line alignment filter     never (0 of 280)      no
#   registry residue filter   63 of 116 rejected    no
#
# So three of the five are no-ops on every input available, in the suite and
# out of it, and a no-op proves nothing in either direction.  The page guard
# does fire, and a duplicate block writes the same value into the same cell,
# which is waste rather than error.  The residue filter fires hard and its
# effect is invisible.
#
# Written down as expected survivors so a later run does not report the same
# five false gaps for ever.  What would change this is a second real .gdb.
MUTATIONS += [
    ('a page claimed by both windows that can see it',
     'if (at < 0 || at >= w->proper) break;',
     'if (at < 0 || at >= w->n) break;',
     'fires 11 times on the 635 MB survey; a duplicate block writes the '
     'same value into the same cell, so it is waste, not error'),
    ('a channel descriptor claimed by both windows',
     'if (start < 0 || start >= w->proper) continue;',
     'if (start < 0 || start >= w->n) continue;',
     'no channel descriptor starts in an overlap on any file to hand, so '
     'this changes nothing anywhere -- a no-op, not a gap'),
    ('a line descriptor claimed by both windows',
     'for (at = 0; at < w->proper && at + DESC_SIZE <= w->n; at++) {',
     'for (at = 0; at < w->n && at + DESC_SIZE <= w->n; at++) {',
     'nor does any line descriptor: 0 of 280 candidates lie in an overlap'),
    ('the line table not filtered to the channel table alignment',
     'if (used[c->v[i].off % DESC_SIZE]) push_line(', 'push_line(',
     'the filter rejects 0 of 280 candidates on the survey, so removing it '
     'removes nothing; the comment that claimed otherwise is corrected'),
    ('every registry residue kept, not the dominant one',
     '''    for (i = 0; i < n; i++)
        if (v[i].off % REG_RECORD_SIZE == best) v[keep++] = v[i];
    return keep;''',
     '''    return n;''',
     'rejects 63 of 116 candidates and neither the picture nor --print info '
     'changes, so the 63 were unnecessary rather than demonstrably wrong'),
    ('a unit put on the channel after its own',
     'n = strtol(who + 2, &end, 10) - (int64_t)g->chan_first;',
     'n = strtol(who + 2, &end, 10) - (int64_t)g->chan_first + 1;'),
    ('a registry count taken at its word',
     """        r.n > REG_MAX_RECORDS || g->nregs""",
     """        g->nregs"""),
    ('feet taken for meters',
     'if (best.prj[0] && best.unit != 0.0 && fabs(best.unit - 1.0) > 1e-9) {',
     'if (best.unit < 0.0) {'),
    ('the display pair not asked which columns are the position',
     'else if (strcmp(k, "DB_CHAN_X") == 0)',
     'else if (strcmp(k, "DB_CHAN_") == 0)'),
    ('a leap year taken for a common one',
     'leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;',
     'leap = 0;'),
    ('tie lines not told from the rest',
     'tie += l->kind == 2;',
     'tie += l->kind == 0 && l->flight < 0;'),
]
