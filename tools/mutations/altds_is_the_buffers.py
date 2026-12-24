"""buffer.c -- the alternate dataset belongs to the buffer it is in.

`:ds#` goes back to the dataset shown before this one.  Which dataset that is
is a fact about one workspace, not about the program: two buffers hold two
sets of datasets, and a position in one means nothing in the other.

So it parks and unparks with the rest of the workspace, like `cur` beside it.
The header on park() states the rule -- "Adding a field to the workspace means
adding it here twice and to gty_buffer once" -- and the buffer-isolation test
is what enforces it: a field left behind leaks between two buffers whose
serializations must differ.

Left out of park, the alternate a buffer had would be lost on the way out and
whatever the *other* buffer left behind would answer `:ds#` on the way back
in -- a flip to a dataset the user has not looked at, in a survey they may
not have open.
"""
SOURCE = 'src/app/buffer.c'
MUTATIONS = [
    ('the alternate not carried into a parked buffer',
     '    b->altds = a->altds;',
     '    ;'),

    ('the alternate not brought back out of one',
     '    a->altds = b->altds;',
     '    ;'),
]
