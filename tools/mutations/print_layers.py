"""draw.c -- the layer list, without a terminal to draw it in.

:layers opens a panel.  Which layers are hidden is the part a program could
not ask for at all: --print status names the active dataset and no other,
and --print stats reports on the cache and the frames.  So a script that
stacks three surveys and hides one has no way to check that it took, and a
session reloaded with a layer hidden reads exactly like one with none.

Found asking what a script can learn about a stack, after --print buffers
closed the same gap for :ls.  :marks was left alone on purpose: a script
that sets a mark knows what it set, and an option nobody needs is a path
that can be wrong.  Two of the four panels have a --print form now and two
do not, and that asymmetry is a decision rather than an oversight.

The rows come from one function, so the panel and the print cannot drift --
the test compares them line by line for that reason.  The rest of the test
asserts the one fact the status line cannot carry: the word "hidden", on
the row of the layer that is, and absent when none is.

The last mutation is the quiet one.  Reporting every layer hidden makes the
option look like it works -- the word is there, the rows are there -- and
tells a script the opposite of the truth about two layers out of three.
"""
SOURCE = 'src/app/draw.c'
MUTATIONS = [
    ('the option gone, so a stack cannot be asked about again',
     '    if (strcmp(what, "layers") == 0)  { layers_text(a, out);  return 0; }',
     '    ;'),

    ('the panel filled from somewhere else, so the two can drift',
     '    } else if (a->help_kind == GTY_HELP_LAYERS) {\n'
     '        layers_text(a, &raw);',
     '    } else if (a->help_kind == GTY_HELP_LAYERS) {\n'
     '        gty_buf_printf(&raw, "  Layers\\n\\n");'),

    ('the stack listed bottom first, so the list does not read as it draws',
     '    for (i = a->nds - 1; i >= 0; i--) {',
     '    for (i = 0; i < a->nds; i++) {'),

    ('hidden never said, which is the one thing status cannot carry',
     '                      d->shown ? "" : "   hidden");',
     '                      "");'),

    ('every layer called hidden, so the answer is confidently wrong',
     '                      d->shown ? "" : "   hidden");',
     '                      "   hidden");'),
]
