"""app.c -- what the difference borrows, and what undo really restores.

Every mutation here is a way for state to leak between the difference's
borrowed presentation, the per-dataset slots, and the undo stacks.  The
first is the bug that shipped: the command-driven tests never saw it
because the clobber came from the snapshot taken around every *event*,
so the fixtures for these drive keys, not commands.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('the borrowed set saved into the slot',
     '''    if (a->diff) return;
    d->cmap = a->cmap;''',
     '''    d->cmap = a->cmap;'''),

    ('ternary survives a close',
     '''    a->swipe = 0;
    a->ternary = 0;
    if (a->diff) { a->diff = 0; load_dataset(a); }''',
     '''    a->swipe = 0;
    if (a->diff) { a->diff = 0; load_dataset(a); }'''),

    ('the spread table left out of the snapshot',
     '        memcpy(u->ds[i].tf, a->ds[i].tf, sizeof u->ds[i].tf);\n',
     ''),

    ('the stacks kept across a close',
     '''        leave_composites(a);
        /* Same reason as :open: the stacks name slots by position. */
        a->n_undo = a->n_redo = 0;''',
     '''        leave_composites(a);'''),

    ('the stacks kept across a layer reorder',
     '''            a->n_undo = a->n_redo = 0;
            if (a->diff) borrow_diff(a);''',
     '''            if (a->diff) borrow_diff(a);'''),

    ('undo lands in a difference undressed',
     '''    /* Landing in a difference: the live fields were just loaded from the
       slot, which holds the dataset's own presentation on purpose, so the
       difference's borrowed dressing has to be put on again. */
    if (a->diff) borrow_diff(a);
''',
     ''),

    ('a switch under a difference keeps the old dressing',
     '''    if (a->diff) borrow_diff(a);
    relink(&a->view, from, a->raster);''',
     '''    relink(&a->view, from, a->raster);'''),
]
