"""draw.c -- the buffer list, without a terminal to draw it in.

:ls opens a panel, and a panel is the one answer a program cannot read.
:info and :messages both have a --print form; :ls was the fourth list and
had none, so `--cmd ls` set a panel nothing would ever draw and exited 0
with no output.  A script asking which buffer it was in got success and
silence, which is the shape this program treats as worse than a refusal.

Found by driving a two-buffer workflow from --cmd and asking for the list
the buffers topic documents.

The rows come from one function now.  Extracting it is what makes the
option honest rather than a second implementation that starts out agreeing:
the test compares the printed text against the panel's line by line, which
is a check about them being one thing, not about each looking right.  Two
lists looking right separately is how every drift in this program began.

The last mutation is the one to read twice.  A --print word that answers
everything is worse than one that answers nothing: a script asking for
"bufers" would get the buffer list and never learn it had misspelled the
question.
"""
SOURCE = 'src/app/draw.c'
MUTATIONS = [
    ('the option gone, so a script asking gets nothing again',
     '    if (strcmp(what, "buffers") == 0) { buffers_text(a, out); return 0; }',
     '    ;'),

    ('the panel filled from somewhere else, so the two can drift',
     '    } else if (a->help_kind == GTY_HELP_BUFFERS) {\n'
     '        buffers_text(a, &raw);',
     '    } else if (a->help_kind == GTY_HELP_BUFFERS) {\n'
     '        gty_buf_printf(&raw, "  Buffers\\n\\n");'),

    ('the current buffer unmarked, so % says nothing',
     "                      live ? '%' : (i == a->altbuf ? '#' : ' '),",
     "                      ' ',"),

    ('a misspelled word answered anyway',
     '    return -1;\n'
     '}\n'
     '\n'
     'void log_stats(gty_app *a)',
     '    buffers_text(a, out);\n'
     '    return 0;\n'
     '}\n'
     '\n'
     'void log_stats(gty_app *a)'),
]
