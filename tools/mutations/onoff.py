"""app.c -- the one place `on`, `off` and a bare toggle are spelled."""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('a bare switch flips rather than turning it on',
     'if (!*rest)                   return 1;',
     'if (!*rest)                   return !now;'),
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
