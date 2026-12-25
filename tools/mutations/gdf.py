SOURCE = 'src/data/gdf.c'
MUTATIONS = [
    ('the null a column declares not honored',
     'return c->has_null && v == c->null ? NAN : v;',
     'return v;'),
    ('a D exponent not read',
     "buf[i] = s[i] == 'D' || s[i] == 'd' ? 'e' : s[i];",
     'buf[i] = s[i];'),
    ('the widths believed when the records say otherwise',
     'y->how = exact ? BY_WIDTH : words ? BY_WORD',
     'y->how = exact ? BY_WIDTH : words ? BY_WIDTH'),
    ('words preferred to widths, so touching values run together',
     'y->how = exact ? BY_WIDTH : words',
     'y->how = words'
     ' ? BY_WORD : exact ? BY_WIDTH : words',
     'It changes nothing, because touching values are fewer words than '
     'columns and so never agree with the count.  Where the count does '
     'agree the two readings are the same numbers.  Width is asked first '
     'all the same: a blank field and a text field with a blank in it '
     'cancel out in the count and not in the columns.'),
    ('a last record cut in half taken for a reading',
     'if (cut && n < y.whole && k > 0) { lost = 1; break; }',
     ''),
    ('degrees preferred to the grid the survey was laid out in',
     '    if (d->x < 0 || d->y < 0) {',
     '    if (1) {'),
    ('a zone taken as GDA94 when the file does not say',
     'if (!gda94 == !gda2020) return 0;',
     ''),
    ('stations joined up because they share a line number',
     'v->lines = d.line >= 0 && gty_runs_are_lines(v->x, v->y, key, rows);',
     'v->lines = d.line >= 0;'),
    ('a type called DATA expected to say so',
     'return d->data >= 0 && d->prefix ? -1 : d->data;',
     'return d->data >= 0 && d->t[d->data].name[0] ? -1 : d->data;'),
    ('arrays kept ahead of the columns behind them',
     '(c->repeat > 1) != pass) continue;',
     '0 * pass) continue;'),
]
