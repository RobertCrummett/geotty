"""app.c -- the quit guard and the session's arrival.

The two halves of the session bargain that live in app.c rather than in
session.c: :q must ask while the session is unwritten, and a session line
that fails must stop the load rather than leave a state that looks like
the file and is not it.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('quit stops asking',
     '        if (!a->cmd_bang && gty_session_dirty(a)) {',
     '        if (0) {'),

    ('a failing session line shrugged past',
     '''    for (c = 0; c < cfg->nsession_cmds; c++)
        if (gty_app_command(a, cfg->session_cmds[c]) != 0) {''',
     '''    for (c = 0; c < cfg->nsession_cmds; c++)
        if (gty_app_command(a, cfg->session_cmds[c]) < -1) {'''),
]
