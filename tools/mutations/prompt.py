"""The command line as somebody typing sees it: the caret and the answer.

Two faults reported from use, and the shape of both is that the row shows
something true of a moment that has passed.  The caret was never drawn at
all, so with a completion's answer written after the line there was
nothing saying where the typing ended and the suggestion began; and the
answer stayed put while the line changed underneath it.

Neither shows up in a value or a picture, which is why they are here: a
mutation of each produces a prompt that looks like a working prompt.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('a completion answer kept after the line has changed',
     '''        a->status[0] = 0;
        if (a->cmdlen + n < (int)sizeof a->cmdline) {''',
     '        if (a->cmdlen + n < (int)sizeof a->cmdline) {'),

    ('and kept after a backspace',
     '''            a->status[0] = 0;
            /* One character, not one byte''',
     '            /* One character, not one byte'),
]
