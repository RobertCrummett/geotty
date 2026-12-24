"""app.c -- capability replies that arrive after the probe gave up.

The probe waits a quarter of a second.  Everything here is about what happens
to an answer that comes later: it used to be dropped, and a terminal that had
said it draws Sixel went on drawing quadrants for the session.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('a late reply dropped again, as it was before',
     '''    if (ev->kind == GTY_EV_NAME || ev->kind == GTY_EV_DA) {
        late_capability(a, ev);
        return;
    }''',
     ''''''),
    ('a late reply overrides a backend that was named',
     '    if (a->gfx_explicit) return;\n    want = auto_backend(a);',
     '    want = auto_backend(a);'),
    ('the reply is taken but the backend never follows it',
     '''    g = gty_gfx_create(want);
    if (!g) return;
    use_backend(a, g);''',
     '''    g = gty_gfx_create(want);
    if (!g) return;
    g->destroy(g);'''),
    ('the sixel attribute ignored, so the answer says nothing',
     '        a->caps.sixel = ev->ok;',
     '        a->caps.sixel = 0;'),
    ('the terminal name thrown away',
     '        snprintf(a->caps.name, sizeof a->caps.name, "%s", ev->text);',
     '        a->caps.name[0] = 0;'),
    # Reporting rather than switching is the whole of the bare :gfx fix.
    ('bare :gfx switches to the fallback again instead of reporting',
     '''        if (!*rest) {
            const char *auto_name = auto_backend(a);''',
     '''        if (0) {
            const char *auto_name = auto_backend(a);'''),
    ('gfx auto does not clear the override',
     '            a->gfx_explicit = 0;\n            use_backend(a, g);',
     '            use_backend(a, g);'),
    ('naming a backend does not set the override',
     '''        a->gfx_explicit = 1;
        use_backend(a, g);''',
     '''        use_backend(a, g);'''),
]
