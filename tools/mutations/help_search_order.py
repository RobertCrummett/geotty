"""help.c -- what a word search puts first, and how much of it there is.

Two faults in one list, both of them about the answer being present and
unreachable.

`:h zoom` listed eighteen of the manual's thirty topics.  Second of the
eighteen was `agent` -- the topic that is marked hidden, left out of the
index by gty_help_render_index, and written for a program rather than a
person -- on ten mentions, above `motion`, which is the topic about moving
around.  And the thing a reader typing "zoom" almost certainly wants, the
`:z[oom]` command with its arguments, was printed below all eighteen rows.

`:h colormap` was the same shape: fourteen topics, `agent` third, and
`:cmap` and `:invert` underneath them.

The comment on the command block already said why the commands are there --
"a reader searching for a word is usually asking how do I do this, and the
answer is often a command rather than a paragraph".  The commands were
added for that reason and then buried under the paragraphs.  This is that
principle applied one step further: a search result that does not fit on
the screen has not answered.

A hidden topic sorts after every visible one whatever its count, and the
list stops at eight rows.

A third fault in the same output, found afterward by asking what a
command-only word answers.  `:h quit` -- the command for leaving appears in
no topic, which is the case the command block was written for -- said "quit
is in no topic" and then "and 1 command", continuing a list that was empty.
The keys block a few lines above has guarded exactly this since it was
written: one rule, told to one of the two places that needed it.

The last mutation is not a mutation of the ordering but of the sentence
about it.  The first draft of the cut line read "... and 10 more, each
mentioning it less often", which is false the moment a tie or a hidden
topic is among them -- agent mentions zoom exactly as often as terminal,
which is shown.  A count is true; a reason has to be true of every one of
them.  It says "... and 10 more" and nothing else, and the mutation puts
the claim back.
"""
SOURCE = 'src/app/help.c'
MUTATIONS = [
    ('a hidden topic allowed to head a search again',
     '            if (!t[i].hidden != !t[best].hidden) {\n'
     '                if (!t[i].hidden) best = i;\n'
     '            } else if (hits[i] > hits[best]) best = i;',
     '            if (hits[i] > hits[best]) best = i;'),

    ('hidden preferred instead, which is the same fault reversed',
     '                if (!t[i].hidden) best = i;',
     '                if (t[i].hidden) best = i;'),

    ('the count no longer ordering the visible topics',
     '            } else if (hits[i] > hits[best]) best = i;',
     '            } else if (i < best) best = i;'),

    ('the list uncut, so the command is under eighteen rows again',
     '        if (order >= GTY_HELP_TOPIC_ROWS) {',
     '        if (0) {'),

    ('"and" said when nothing came before it',
     '                          (matched || nkey) ? "and " : "", ncmd,',
     '                          "and ", ncmd,'),

    ('"and" never said, so a list of three parts reads as three answers',
     '                          (matched || nkey) ? "and " : "", ncmd,',
     '                          "", ncmd,'),

    ('the cut made silent, so a list that stopped looks like one that ended',
     '            gty_buf_printf(out, "    ... and %d more\\n", matched);',
     '            ;'),
]
