"""app.c -- the working set and the slot it belongs to.

The live fields are a working set; save_dataset writes them back and
load_dataset reads them out.  Fourteen places call save_dataset, and a field
missed on either side is a look that silently reverts, or one file's contrast
quietly applied to another.

Each mutation drops one field from one direction.
"""
SOURCE = 'src/app/app.c'


def drop_save(field, line):
    return ('%s not written back to the slot' % field, line, '')


def drop_load(field, line):
    return ('%s not read back from the slot' % field, line, '')


MUTATIONS = [
    drop_save('the colormap', '    d->cmap = a->cmap;\n'),
    drop_save('the range', '    d->vmin = a->vmin;\n'),
    drop_save('the inversion', '    d->invert = a->invert;\n'),
    drop_save('the spread', '    d->dist = a->dist;\n'),
    drop_load('the colormap', '    a->cmap = d->cmap;\n'),
    drop_load('the range', '    a->vmax = d->vmax;\n'),
    drop_load('the inversion', '    a->invert = d->invert;\n'),
    drop_load('the spread', '    a->dist = d->dist;\n'),
    # The table the spread carries out lives beside the choice, and copying
    # one without the other leaves a dataset saying "equal" and drawing
    # whatever the last one built.
    ('the spread table left behind on the way in',
     '    memcpy(a->tf, d->tf, sizeof a->tf);\n', ''),
    ('the spread table left behind on the way out',
     '    memcpy(d->tf, a->tf, sizeof d->tf);\n', ''),
]
