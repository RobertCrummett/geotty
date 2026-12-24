"""buffer.c -- the limit is what is open, not the highest slot ever used.

`a->nbufs` is a high-water mark.  :bd trims it only when the buffer closed
was the last one, so closing the third of eight leaves seven open, a hole at
slot 3, and nbufs still 8.  Asking nbufs whether there is room then refuses
an :e that has a slot waiting for it, and names a count that is wrong by one
while telling the user to do the thing they have just done.

The mutation is the code as it was: the guard asks nbufs.  Filling all eight
and refusing the ninth passes either way -- it is closing one in the middle
that tells the two measures apart, which is what the group added for it does.
"""
SOURCE = 'src/app/buffer.c'
MUTATIONS = [
    ('the buffer limit asked the high-water mark',
     '''    for (slot = 0; slot < GTY_MAX_BUFFERS && a->bufs[slot].used; slot++) {}
    if (slot >= GTY_MAX_BUFFERS) {
        int open = 0;
        for (i = 0; i < GTY_MAX_BUFFERS; i++) if (a->bufs[i].used) open++;
        snprintf(err, (size_t)errsz, "%d buffers are open, which is the "
                 "limit  (:ls lists, :bd closes one)", open);
        return -1;
    }''',
     '''    for (slot = 0; slot < GTY_MAX_BUFFERS && a->bufs[slot].used; slot++) {}
    if (a->nbufs >= GTY_MAX_BUFFERS) {
        snprintf(err, (size_t)errsz, "%d buffers are open, which is the "
                 "limit  (:ls lists, :bd closes one)", a->nbufs);
        return -1;
    }'''),
]
