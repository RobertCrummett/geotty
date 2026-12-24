"""app.c -- when a session file is replayed, and when it is left alone."""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('replayed under somebody typing at the prompt',
     '    if (!a->session_path[0] || a->cmd_mode) return 0;',
     '    if (!a->session_path[0]) return 0;'),
    ('a broken session retried twice a second',
     '    w->loaded_size = sz;           /* once per version, run or refused */\n',
     ''),
    ('work thrown away without a word',
     'lost ? ", over unwritten changes" : "");',
     '"");'),
    ('a swapped survey back on its side when its file is saved',
     '        gty_vector_swap_xy(fresh);\n\n    gty_cache_destroy(d->cache);',
     '        (void)0;\n\n    gty_cache_destroy(d->cache);'),
]
