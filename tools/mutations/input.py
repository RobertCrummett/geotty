"""input.c -- the VT input decoder: keys, modifiers, mouse, UTF-8."""
SOURCE = 'src/terminal/input.c'
MUTATIONS = [
    ('parameter digits multiplied without a cap',
     '''            if (params[np] < 1000000)
                params[np] = params[np] * 10 + (c - '0');''',
     '''            params[np] = params[np] * 10 + (c - '0');'''),
    ('the modifier parameter not biased by one',
     'int m = 0, bits = param - 1;',
     'int m = 0, bits = param;'),
    ('shift and control swapped',
     '''    if (bits & 1) m |= GTY_MOD_SHIFT;
    if (bits & 2) m |= GTY_MOD_ALT;
    if (bits & 4) m |= GTY_MOD_CTRL;''',
     '''    if (bits & 1) m |= GTY_MOD_CTRL;
    if (bits & 2) m |= GTY_MOD_ALT;
    if (bits & 4) m |= GTY_MOD_SHIFT;'''),
    ('a three-byte character read as two',
     'else if ((c & 0xf0) == 0xe0) { need = 3; *cp = c & 0x0f; }',
     'else if ((c & 0xf0) == 0xe0) { need = 2; *cp = c & 0x0f; }'),
    ('an incomplete character taken as complete',
     'if (n < need) return 0;',
     '(void)0;'),
    ('a stray continuation byte taken as a character',
     "else                 { *cp = 0xfffd; return 1; }   /* stray continuation */",
     'else                 { *cp = (int)c; return 1; }'),
    ('continuation bytes not checked',
     "if ((p[i] & 0xc0) != 0x80) { *cp = 0xfffd; return i; }",
     '(void)0;'),
]
