"""app.c -- typing a command redraws the bottom row, not the picture.

Reported from use: "responsiveness to typing ':' is too slow, and the typing
in the command line is noticably laggy.  Not major lag, just barely too slow,
so that I notice that I am not typing as quickly as I could in vim."

Measured before believing it, in WezTerm on a 1760x989 viewport of
22103_k_a1.grd, with SCINTILLA_FRAME_LOG_MS=0 and characters posted to the
window one at a time.  Every keystroke drew a whole frame:

    53.5 ms (render 12.5, encode 18.3, write 22.7 of 2269 KB)
    82.4 ms (render 27.4, encode 31.7, write 23.3 of 2269 KB)
    101.5 ms (render 29.4, encode 39.8, write 32.3 of 2269 KB)

-- the raster re-rendered and 2.2 MB re-transmitted to change one character
on the bottom row.  Worse, the coarse-while-moving rule reads exactly these
frames, so it fired: the picture dropped to half resolution while a command
was being typed and re-sharpened at each pause, which is the flicker the
report describes as lag.  Eleven characters produced six full frames and
five coarse ones.  Afterwards, thirty-four characters produced one frame.

The cause was not in the command line.  dispatch_event ends with a bare
`a->dirty = 1` for every event, deliberately -- there is no list of which
keys change the picture and any such list would drift from the keys
themselves, which is the argument handle_event's undo snapshot is built on.
So the per-case `dirty` assignments above it are redundant, and `:` redrew
for the same reason `j` does.

The exception is narrow on purpose, and it is a claim on one row rather than
a claim that nothing changed: opening the prompt and editing in it are the
only things that make it.  The run loop clears the claim as soon as it has
drawn, so it cannot be left standing for a later key to inherit.

A guard was written here and taken out again, and the mutation run is what
found it.  The first version claimed the row only when handle_cmdline had
not set `dirty` -- meaning to tell "a character was typed" from "Enter ran a
command that changed the picture".  Mutating the comparison away was NOT
CAUGHT, correctly: `dirty` wins in the run loop, so claiming the row
alongside it changes no behaviour at all.  A guard that cannot be observed
is not a guard.

What does have to be decided is whose row it is.  The manual writes its own
footer there -- how far through it you are, and how to leave -- so leaving
the prompt with the panel up must redraw the panel.  A row written on its
own would put a readout where the footer was and leave it there, because
nothing redraws a still picture afterwards.  The same reason puts `:` in
help_key outside the scroll redraw below it.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('every key redrawing the picture again, including the prompt',
     '    if (!a->status_dirty) a->dirty = 1;',
     '    a->dirty = 1;'),

    ('the prompt no longer claiming the row, so : costs a frame',
     '       added without it. */\n'
     '    a->status_dirty = 1;',
     '       added without it. */\n'
     '    ;'),

    ('typing marking the whole frame again, as it did',
     '        if (sc_status_wanted(a->panel, a->cmd_mode, a->status[0] != 0))\n'
     '            a->status_dirty = 1;\n'
     '        else\n'
     '            a->dirty = 1;',
     '        a->dirty = 1;'),

    ('a readout written over the manual\'s own footer',
     '        if (sc_status_wanted(a->panel, a->cmd_mode, a->status[0] != 0))\n'
     '            a->status_dirty = 1;\n'
     '        else\n'
     '            a->dirty = 1;',
     '        a->status_dirty = 1;'),

    ('the prompt inside the manual scrolling it and redrawing it',
     '    case \':\': enter_cmdline(a); a->count = 0; return;',
     '    case \':\': enter_cmdline(a); break;'),

    ('the run loop with no row-only redraw, so the line never appears',
     '        } else if (a->status_dirty) {\n'
     '            draw_status_frame(a);\n'
     '            a->status_dirty = 0;\n'
     '        }',
     '        }',
     'sc_app_run is the one function the suite cannot enter: it owns the '
     'console and blocks on it, so every test drives events directly and '
     'none of them reaches this branch.  Without it a typed character '
     'changes state and never reaches the screen -- the claim is made and '
     'nothing consumes it -- which is invisible to a state check and '
     'obvious in a photograph.  Covered that way: tools\\shot.ps1 with '
     '-Post ":cmap cet-r2 and more typing here" shows the line on the '
     'status row, and is written down in docs/TESTING.md beside the frame '
     'measurement it was taken with.'),
]
