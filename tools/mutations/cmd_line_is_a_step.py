"""app.c -- a command on the command line is an undo step, as typing it is.

Undo follows events.  --keys is sugar for :normal, which feeds the event
path, so a key given on the command line pushed a step and a command given
beside it did not.  Interactively nothing showed: every command arrives as
the keys that typed it, and the Enter that runs it is an event.  Through the
options it showed plainly.

    geotty --keys j --cmd "cmap turbo" --keys u

undid the pan *and* the colormap.  The snapshot taken before `j` still held
viridis, nothing had recorded the change since, so `u` restored a state from
before both -- one keystroke putting back two things, where :h undo promises
"whatever the last key or command changed".

Found driving an undo workflow from the options and comparing the frames
against the states they should return to.  The first three comparisons all
differed, which looked like undo being broken and was the harness: a whole
`--cmd "a|b|c"` is one option and therefore one step, so undoing it puts
back all three.  That is right -- a pipeline is one line, as it would be
typed -- and the test uses one command per option, which is what "a step per
command" means.

The second mutation is the interesting one and is the mistake the fix made
on its way in.  Noting a --cmd unconditionally also notes :normal, which has
already kept its own books: a second step goes on the stack for one
keystroke, and undo_note clears the redo stack as it goes -- so `--keys uu
--keys ":redo 2"` undid twice and then had nothing to redo.  The counters
tell the two kinds apart, rather than a list of which commands reach the
event loop, because such a list would drift from the commands that do.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('the command line left off the stack again',
     '            if (watch && a->n_undo == nu && a->n_redo == nr)\n'
     '                undo_note(a, &before);',
     '            ;'),

    ('a key noted twice, which loses the redo stack it just built',
     '            if (watch && a->n_undo == nu && a->n_redo == nr)\n'
     '                undo_note(a, &before);',
     '            if (watch) undo_note(a, &before);'),

    ('the snapshot taken after the command rather than before it',
     '        if (watch) undo_capture(a, &before);\n'
     '        if (gty_app_command(a, cfg->cmds[c]) == 0) {',
     '        if (gty_app_command(a, cfg->cmds[c]) == 0) {\n'
     '            if (watch) undo_capture(a, &before);'),
]
