"""zstd.c -- each of the places the format says something that is easy to
have almost right."""
SOURCE = 'src/util/zstd.c'
MUTATIONS = [
    ('the repeat offsets not moved along when there are no literals',
     'if (nlit == 0) v++;', '(void)nlit;'),
    ('the third repeat offset not rotated to the back',
     'if (v != 2) rep[2] = rep[1];', 'if (v == 3 && off != rep[2]) rep[2] = rep[1];'),
    ('a match allowed behind the start of the frame',
     'if (off == 0 || off > made - start) return -1;',
     'if (off == 0) return -1;'),
    ('a symbol of less than one given the first cells, not the last',
     't->cell[--high].sym = (uint8_t)s;', '{ --high; t->cell[0].sym = (uint8_t)s; }'),
    ('the short form of a probability read at full length',
     'bit += (size_t)nb - 1;', 'bit += (size_t)nb;'),
    ('the last weight of a tree weight taken from one state too few',
     'w[nsym++] = t.cell[st[i ^ 1]].sym;', ';'),
    ('a block able to use a tree no block sent',
     'return -1;                              /* no tree to go on using */',
     ';'),
    ('the literals after the last sequence dropped',
     'return (int64_t)(made + (nlit - lit));', 'return (int64_t)made;'),
    ('the checksum not compared',
     'le(p, 4) != checksum(dst + start, made - start)', '0'),
    ('a frame that wants a dictionary decoded without it',
     'if (le(p, idlen) != 0) return -1;', 'if (0) return -1;'),
]
