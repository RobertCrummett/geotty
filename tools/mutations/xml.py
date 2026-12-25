SOURCE = 'src/data/xml.c'
MUTATIONS = [
    ('a > inside quotes ends the tag',
     'if (q) { if (*p == q) q = 0; }',
     'if (0) { }'),
    ('a prefix kept on a name',
     '''            if (*name++ == ':') x->s = name;
        }
        x->n = (size_t)(name - x->s);
        x->attrs = name;''',
     '''            name++;
        }
        x->n = (size_t)(name - x->s);
        x->attrs = name;'''),
    ('a number the end of the file cut through kept',
     'while (x->n > 0 && !blank(x->s[x->n - 1])) x->n--;',
     ';'),
    ('the brackets of a DOCTYPE not counted',
     "depth += *e == '[' ? 1 : *e == ']' ? -1 : 0;",
     ';'),
    ('a root tag longer than the first kilobyte not recognized',
     'if (!x.cut || (size_t)(x.end - x.start) < 2 || *x.start != \'<\')',
     'if (1)'),
]
