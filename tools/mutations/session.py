"""session.c and the quit guard -- what :w keeps, :q must not lose.

Each mutation is a way for the bargain to break quietly: a quit that stops
asking, a write that does not settle the question it answers, a load that
shrugs past a line it could not run, a file without the magic that makes it
one, marks left behind, an equal-area intent forgotten before its first
frame.
"""
SOURCE = 'src/app/session.c'
MUTATIONS = [
    ('the chosen backend left out of the session',
     '''    if (a->gfx_explicit && a->gfx && a->gfx->name)
        sc_buf_printf(out, "gfx %s\\n", a->gfx->name);
''',
     ''),

    ('every backend written, including the ones merely measured',
     'if (a->gfx_explicit && a->gfx && a->gfx->name)',
     'if (a->gfx && a->gfx->name)'),

    ('a depth that was only detected written as though it were asked for',
     '    if (sc_term_colors_forced()) {',
     '    if (1) {'),

    ('the probe left behind',
     '''        sc_view_to_raster(&a->view, a->probe_sx, a->probe_sy, &col, &row);
        sc_buf_printf(out, "probe %.17g %.17g\\n", col, row);
''',
     '        (void)col; (void)row;'),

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

    # The line the round trip cannot see the loss of.  Serialise, reload,
    # serialise: a dropped line is dropped identically on both sides and
    # the two texts agree perfectly, which is why the test names the two
    # numbers as well as comparing the bytes.
    ('the :auto percentiles left out, so a reload hands back 2 and 98',
     '''        if (d->clip_lo != 2.0 || d->clip_hi != 98.0)
            sc_buf_printf(out, "auto %.17g %.17g\\n",
                          d->clip_lo, d->clip_hi);''',
     ''),

    # The other half of the same fault.  A toggle has no way to spell a
    # state, so "labels off" could only be written as the bare word --
    # in a file the manual invites people to edit by hand.
    ('the session writing the bare word for labels off',
     '            sc_buf_printf(out, "grid labels off\\n");',
     '            sc_buf_printf(out, "grid labels\\n");'),

    # A session file is text the manual invites people to edit by hand, and
    # an editor that saves UTF-8 with a mark returns it beginning ef bb bf.
    # The magic was compared at offset zero, so the file stopped being a
    # session and was refused as "not a raster this program reads".
    ('the magic compared without allowing for a byte-order mark',
     '    size_t k = bom(bytes, n);',
     '    size_t k = 0;'),

    # And fixing only that is a trap: the file is then recognised and fails
    # on its own first line, dispatched as a command nobody typed.
    ('the mark left on the first line of a session that was recognised',
     '    p += bom(p, strlen(p));',
     ''),
]
