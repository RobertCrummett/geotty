SOURCE = 'src/data/tilecache.c'
MUTATIONS = [
    ('the level left out of the key',
     '''        if (c->ents[s].level == level && c->ents[s].tx == tx &&
            c->ents[s].ty == ty)''',
     '''        if (c->ents[s].tx == tx &&
            c->ents[s].ty == ty)'''),
    ('eviction takes the most recently used',
     'for (s = c->tail; s != EMPTY; s = c->ents[s].prev) {',
     'for (s = c->head; s != EMPTY; s = c->ents[s].next) {'),
    ('the probe cluster not repaired after a removal',
     '''        if (((i - home) & c->mask) >= ((i - hole) & c->mask)) {''',
     '        if (0) {'),

    # The two below are expected to survive, and the fourth element says why.
    # Without that, every run of this file reports two gaps that are not
    # gaps, and somebody eventually "fixes" one of them.
    ('the level left out of the hash',
     'uint64_t parts[3] = { (uint64_t)level, (uint64_t)tx, (uint64_t)ty };',
     'uint64_t parts[3] = { 0, (uint64_t)tx, (uint64_t)ty };',
     'the hash decides distribution, not identity -- find_bucket compares '
     'the whole key, so ignoring the level costs collisions and nothing else'),
    ('the held tile evicted like any other',
     'if (c->ents[s].state == SLOT_READY && s != c->held) {',
     'if (c->ents[s].state == SLOT_READY) {',
     'reachable only when every other slot is LOADING, which needs workers '
     'and more outstanding reads than slots; capacity is floored at eight '
     'and synchronous mode never leaves a slot loading across a call.  Named '
     'as untested where the guard is'),
]
