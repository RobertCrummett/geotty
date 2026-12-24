"""plat_win.c -- listing a directory for the command line's Tab.

The only part of the platform layer a test can drive without a terminal,
and the part where a wrong answer is silent: a completion that finds
nothing looks exactly like a directory that holds nothing.
"""
SOURCE = 'src/platform/windows/plat_win.c'
MUTATIONS = [
    ('a path matched with the case the filesystem ignores',
     '        if (plen && !ci_prefix(name, prefix, plen)) { free(name); continue; }',
     '        if (plen && strncmp(name, prefix, plen) != 0) { free(name); continue; }'),

    ('a directory completed without the separator that walks into it',
     '''        if (isdir) {
            name = gty_xrealloc(name, len + 2);''',
     '''        if (0) {
            name = gty_xrealloc(name, len + 2);'''),

    ('nothing found reported as a directory that cannot be read',
     '''        return (e == ERROR_FILE_NOT_FOUND ||
                e == ERROR_NO_MORE_FILES) ? 0 : -1;''',
     '''        (void)e;
        return -1;'''),
]
