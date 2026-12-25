"""app.c -- Enter follows a reference in the manual, Ctrl-O comes back.

Every topic ends by naming its neighbors and there was nothing to do with
a name but read it and type it.  The pieces here are each easy to get nearly
right: which reference on a line that has two, a reference the panel's own
word-wrap broke across two lines, the rows of the index that have no ":h" in
them at all, and coming back to the line that was left.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    # "(:h marks  :h undo)": the one the cursor is on or before.  Without
    # the test the first is always taken and the second can only be typed.
    ('the first reference on a line taken wherever the cursor is',
     '        if (w != line || col < e) return 1;',
     '        return 1;'),

    # Prose is filled to the window and the fill breaks at any space,
    # including the one inside ":h session".
    ('a reference wrapped across two lines not followed',
     '''        if (i + 2 == len) {
            /* The line ends here, so the word is on the next one. */
            w = help_line(a, at + 1, &wl);
            if (!w) continue;
            j = 0;
        } else if (line[i + 2] == ' ') {''',
     '''        if (i + 2 == len) {
            continue;
        } else if (line[i + 2] == ' ') {'''),

    # :hillshade, :hist and :help all begin ":h".
    ('any command beginning with h read as a reference',
     '''        } else {
            continue;                   /* :hillshade, :hist, :help */
        }''',
     '''        } else {
            j = i + 2;
        }'''),

    # The index says "    tu[tor]   A first lesson" and no ":h" anywhere.
    ('a row of the index is not a topic to open',
     '    if (a->help_kind != GTY_HELP_INDEX && a->help_kind != GTY_HELP_SEARCH &&\n'
     '        !(a->help_which &&\n'
     '          strcmp(((const gty_help_topic *)a->help_which)->name, "words") == 0))\n'
     '        return 0;\n'
     '    i = 0;',
     '    if (1) return 0;\n'
     '    i = 0;'),

    # ...but only its rows: the sentence above the list has a first word too.
    ('any line of the index read as a row',
     '    if (i != 4) return 0;',
     '    if (0) return 0;'),

    # Back means the line that was left, not the top of the topic.
    ('coming back to the top instead of to the line',
     '    a->help_cur = a->help_trail[a->nhelp_trail].cur;',
     '    a->help_cur = 0;'),

    # What was being shown has to be restored as well as where: a search
    # list is a kind, a word and no topic.
    ('coming back to a search as though it were the index',
     '    a->help_kind  = a->help_trail[a->nhelp_trail].kind;',
     '    a->help_kind  = GTY_HELP_INDEX;'),

    # Nothing is pushed for a step that did not happen.
    ('a failed step still remembered',
     '''    if (!gty_help_resolve(name, amb, &namb, 4)) {
        status(a, "%s is not a topic   (:h for the index)", name);
        return;
    }''',
     '''    if (!gty_help_resolve(name, amb, &namb, 4)) {
        status(a, "%s is not a topic   (:h for the index)", name);
    }''',
     'no line of the manual at eighty columns has ":h" followed by a word '
     'that is not a topic except ":h TOPIC", and open_help turns that into '
     'a word search rather than a failure; the guard is for a line nobody '
     'has written yet'),

    # Eight deep, dropping the oldest: the ninth step must not write past
    # the end.
    ('the ninth step written past the end of the trail',
     '''    if (a->nhelp_trail == (int)(sizeof a->help_trail /
                                sizeof a->help_trail[0])) {''',
     '''    if (0 && a->nhelp_trail == (int)(sizeof a->help_trail /
                                sizeof a->help_trail[0])) {'''),

    # A trail belongs to one reading.
    ('the trail kept after the panel closes',
     '        if (!a->panel) a->nhelp_trail = 0;',
     '        if (0) a->nhelp_trail = 0;'),

    # Enter reaches the panel at all: it is a special key, and special keys
    # are dispatched somewhere the panel does not look.
    ('Enter not routed to the panel',
     '            if (a->panel)             handle_char(a, GTY_K_ENTER, 0);\n'
     '            else if (GTY_SELECTING(a))',
     '            if (GTY_SELECTING(a))'),
]
