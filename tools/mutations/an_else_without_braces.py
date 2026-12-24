"""help.c -- the else that did not cover the line indented under it.

`geotty --help` ends by naming the topic written for programs: "geotty --help agent
a reference for programs driving geotty, with examples".  Its own comment says it
is "said out here and not in the panel", and the documentation standard says
why -- two audiences, and one text serving both serves neither.

It was said in both.  The `else` had no braces, so it covered the printf
directly beneath it and nothing else; the agent line was indented as though it
belonged to the branch and compiled as though it did not.  Every :h index a
person opened carried a sentence about running --help from a shell.

Nothing caught it, for two reasons worth keeping.  The test beside it checks
that the two forms differ -- the panel has no "geotty [options]", the printed form
no "Escape closes this" -- and it never asked about this line, so the assertion
that would have failed is the one nobody wrote.  And gcc had been calling it
-Wmisleading-indentation the whole time: check.ps1 built with gcc, read the
exit status, and threw the warnings away.

The mutation is the code as it was.  It is caught by the two CHECKs added with
the fix, one per form, and by nothing else in the suite.
"""
SOURCE = 'src/app/help.c'
MUTATIONS = [
    ('the agent line escaping the else it is indented into',
     '    if (for_panel) {\n'
     '        gty_buf_printf(out, "\\n  q or Escape closes this.  j k move, "\n'
     '                           "Enter opens the topic on a row,\\n"\n'
     '                           "  Ctrl-O comes back.\\n");\n'
     '    } else {\n'
     '        gty_buf_printf(out, "\\n  geotty --help all prints every topic at once.  "\n'
     '                           "Inside the viewer, :h\\n  opens this list and "\n'
     '                           ":h TOPIC opens one.\\n");\n'
     '        /* Said out here and not in the panel.  Somebody reading the manual\n'
     '           at a keyboard is looking for how to move around a raster; a\n'
     '           program running --help from a shell is looking for how to be\n'
     '           driven, and this is the one line that tells it where that is.\n'
     '         *\n'
     '           It was not: written without braces, indented as though it were\n'
     '           part of the `else` and compiled as though it were not, so every\n'
     '           :h index carried it too.  The braces are the fix rather than a\n'
     '           re-indent, because this is the shape the mistake cannot recur in. */\n'
     '        gty_buf_printf(out, "\\n  geotty --help agent   a reference for programs "\n'
     '                           "driving geotty, with examples\\n");\n'
     '    }',
     '    if (for_panel)\n'
     '        gty_buf_printf(out, "\\n  q or Escape closes this.  j k move, "\n'
     '                           "Enter opens the topic on a row,\\n"\n'
     '                           "  Ctrl-O comes back.\\n");\n'
     '    else\n'
     '        gty_buf_printf(out, "\\n  geotty --help all prints every topic at once.  "\n'
     '                           "Inside the viewer, :h\\n  opens this list and "\n'
     '                           ":h TOPIC opens one.\\n");\n'
     '        /* Said out here and not in the panel.  Somebody reading the manual\n'
     '           at a keyboard is looking for how to move around a raster; a\n'
     '           program running --help from a shell is looking for how to be\n'
     '           driven, and this is the one line that tells it where that is. */\n'
     '        gty_buf_printf(out, "\\n  geotty --help agent   a reference for programs "\n'
     '                           "driving geotty, with examples\\n");'),
]
