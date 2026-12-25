SOURCE = 'src/data/surfer.c'
MUTATIONS = [
    ('rows read from the north',
     '    g.row = -g.row;\n',
     '    g.off = s.off;\n'),
    ('nodes taken for corners',
     'r->gt.a[0] = s.x0 - s.dx / 2;',
     'r->gt.a[0] = s.x0;'),
    ('spacing counted in nodes rather than gaps',
     '(v[1] - v[0]) / (double)(s->nx - 1)',
     '(v[1] - v[0]) / (double)(s->nx)'),
    ('blanking always an equality',
     'if (!s.blank_is_exact) gty_flat_blank_from(r, s.blank);',
     ''),
    ('a section nothing knows not stepped over',
     '        at += len;\n',
     ''),
]
