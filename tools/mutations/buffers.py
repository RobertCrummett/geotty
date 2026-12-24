"""buffer.c -- what a park must carry and what a buffer must refuse.

The isolation invariant is the serializer: a buffer's session text before
being parked and after coming back must be identical bytes, and nothing
done in one buffer may appear in another's.  Each mutation here leaves one
thing behind on the way out, or lets one rule slip.

The one-system rules own mutation is no longer here.  It anchored on a
string comparison that admit_by_system.py replaced with a comparison of
projections, and that file carries the same intent -- "everything
admitted, so one buffer holds two grounds" -- against the line that now
decides it.  Re-anchoring a copy here would have been two mutations for
one property, in two files, with only one of them near the reasoning.
"""
SOURCE = 'src/app/buffer.c'
MUTATIONS = [
    ('the contour left behind on park',
     '    b->contour = a->contour;\n',
     ''),

    ('the stack left behind on park',
     '    b->stack = a->stack;\n',
     ''),

    ('the marks left behind on park',
     '    memcpy(b->marks, a->marks, sizeof b->marks);\n',
     ''),

    ('the coordinate system forgotten across a round trip',
     '    memcpy(b->crs, a->crs, sizeof b->crs);\n',
     ''),

    ('a parked buffer never dirty',
     '''    /* Frozen while parked, so the answer :q wants is taken now, while the
       serializer can still see the live state. */
    b->dirty = gty_session_dirty(a);''',
     '''    b->dirty = 0;'''),

    ('a new buffer inherits the old colormap',
     '''    a->cmap = gty_colormap_by_name("viridis");
    a->invert = 0;''',
     '''    a->invert = 0;'''),
]
