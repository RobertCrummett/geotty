"""app.c -- vim's rule about where a command's name stops, and the alternate.

Reported from use: ":ds# (previous data set) does not work, :ds1 and :ds2 do
not work.  I have to use more rigid syntax that does not feel so vim like,
:ds 1 etc."

Both halves were true and they are two faults, not one.

The first is the parser.  The verb ran to the first space, so `:ds2` was a
command called "ds2" and got "unknown command: ds2 -- did you mean ds?".  vim
splits the name where the argument begins, and an argument that cannot be
part of a name needs no space in front of it: `:b2`, `:e!`, `:bar?`.  The
last two were already taken off the verb here, one block apart, each with a
comment saying it was grammar rather than part of the name -- so the rule was
written down twice and applied to punctuation only.

A digit and a `#` end the verb now.  No command in help.c's table contains
either, so this cannot cut a name in half, and it is one rule rather than an
argument grammar per command: `:ds2`, `:bu2`, `:band2` and `:zoom3` all
follow without any of them knowing about it.  `n > 0` keeps a line that
begins with one from becoming an empty verb.

The second is that there was no alternate dataset to go to.  Buffers have
had one since they existed and `:ls` prints a `#` against it -- and `:bu#`
was refused too, so the one row in that list naming a shortcut named one
that could not be typed.  `B` did it and only `B` did.

Datasets had neither.  Comparing two channels of a survey is a flip, and tab
walks all of them, which stops being a flip the moment a third is open; so
the flip meant naming one of them every time.

Where the alternate is cleared is the part worth reading twice, and the first
attempt got it wrong in the direction that loses something useful.  A close
and a layer reorder renumber what is left, and a position is not a dataset
once the positions have moved -- the rule the undo stacks are already emptied
by.  An open does *not* renumber: a new dataset is appended, every existing
position still means what it meant, and going back to what you were looking
at before you opened it is exactly what somebody wants.  Clearing it there as
well was written, and the test caught it.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('the verb running to the space again, so :ds2 is a command name',
     '        if (n > 0 && (isdigit((unsigned char)line[n]) || line[n] == \'#\'))\n'
     '            break;',
     '        ;'),

    ('a digit ending the verb but not a #',
     '        if (n > 0 && (isdigit((unsigned char)line[n]) || line[n] == \'#\'))\n'
     '            break;',
     '        if (n > 0 && isdigit((unsigned char)line[n])) break;'),

    ('the first character ending the verb too, so every name is empty',
     '        if (n > 0 && (isdigit((unsigned char)line[n]) || line[n] == \'#\'))\n'
     '            break;',
     '        if (isdigit((unsigned char)line[n]) || line[n] == \'#\') break;'),

    ('no alternate dataset recorded, so :ds# has nowhere to go',
     '    a->altds = a->cur;\n'
     '    a->cur = to;',
     '    a->cur = to;'),

    ('the alternate left pointing past a close, at a dataset that moved',
     '        a->cur = a->altds = gone < a->nds ? gone : a->nds - 1;',
     '        a->cur = gone < a->nds ? gone : a->nds - 1;'),

    ('a reorder leaving the alternate on a position that has moved',
     '        a->ds[to] = moved;\n'
     '        a->cur = a->altds = to;',
     '        a->ds[to] = moved;\n'
     '        a->cur = to;'),

    ('the alternate set at startup to something never shown',
     '    a->cur = a->altds = 0;',
     '    a->cur = 0;\n    a->altds = 1;'),

    (':ds# taken as a name to search for, which is what it used to be',
     '            if (strcmp(rest, "#") == 0) {\n'
     '                if (a->altds == a->cur) {',
     '            if (0) {\n'
     '                if (a->altds == a->cur) {'),

    (':bu# refused again, as the mark in :ls always was',
     '        if (strcmp(rest, "#") == 0) {\n'
     '            if (a->altbuf == a->curbuf || !a->bufs[a->altbuf].used) {',
     '        if (0) {\n'
     '            if (a->altbuf == a->curbuf || !a->bufs[a->altbuf].used) {'),

]
