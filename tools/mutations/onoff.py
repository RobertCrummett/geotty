"""app.c -- the one place `on`, `off` and a bare toggle are spelled."""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('a bare toggle turns it on rather than flipping it',
     'if (!*rest)                   return !now;',
     'if (!*rest)                   return 1;'),
    ('on and off swapped',
     '''    if (strcmp(rest, "on") == 0)  return 1;
    if (strcmp(rest, "off") == 0) return 0;''',
     '''    if (strcmp(rest, "on") == 0)  return 0;
    if (strcmp(rest, "off") == 0) return 1;'''),
    ('anything at all read as on',
     '''    if (strcmp(rest, "off") == 0) return 0;
    return -1;
}''',
     '''    if (strcmp(rest, "off") == 0) return 0;
    return 1;
}'''),
]
