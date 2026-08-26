"""session.c and the quit guard -- what :w keeps, :q must not lose.

Each mutation is a way for the bargain to break quietly: a quit that stops
asking, a write that does not settle the question it answers, a load that
shrugs past a line it could not run, a file without the magic that makes it
one, marks left behind, an equal-area intent forgotten before its first
frame.
"""
SOURCE = 'src/app/session.c'
MUTATIONS = [
    ('a fitted view written as its number',
     '''        sc_buf_printf(out, "fit\\n");
    else
        emit_view(out, a, a->view.cx, a->view.cy, a->view.scale);''',
     '''        emit_view(out, a, a->view.cx, a->view.cy, a->view.scale);
    else
        emit_view(out, a, a->view.cx, a->view.cy, a->view.scale);'''),

    ('the magic line dropped from the file',
     '    sc_buf_printf(out, "%s\\n", MAGIC);\n',
     ''),

    ('marks left out of the session',
     '''        if (!m->set || c == '\\'') continue;
        emit_view(out, a, m->cx, m->cy, m->scale);
        sc_buf_printf(out, "mark %c\\n", c);''',
     '''        if (!m->set || c == '\\'') continue;'''),

    ('writing does not settle the question quitting asks',
     '''    snprintf(a->session_path, sizeof a->session_path, "%s", path);
    sc_buf_free(&a->session_base);
    a->session_base = text;              /* written and baseline are one */
    return 0;''',
     '''    snprintf(a->session_path, sizeof a->session_path, "%s", path);
    sc_buf_free(&text);
    return 0;'''),

    ('everything is always clean',
     '''    differ = now.len != a->session_base.len ||
             memcmp(now.data, a->session_base.data, now.len) != 0;''',
     '''    differ = 0;'''),
]
