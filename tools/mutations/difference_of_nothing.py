"""app.c -- a difference of nothing says so.

:diff exists to answer "are these two the same": two epochs of a survey, a
grid against its own export, a channel before and after a correction.  When
the answer was yes, `a` said

    auto range -1 .. 1  (symmetric, 2-98%)

which reads as a real disagreement of one unit either way.  It is the widen
diff_range does when there is nothing to stretch -- m falls to zero and is
raised to one so the scale has a width -- and nothing said that had
happened.  The plain path has said "every sample on screen is X" for the
same case since widen_flat was written.  One rule, told to one path.

Found comparing the six geodawn channels as Geosoft grids against the
GeoTIFFs of the same channels.  Two independent readers agreeing exactly on
1338x979 samples, six times over, and the status line describing a band of
noise that is not there.  The agreement is the finding worth having; the
message was hiding it.

The second mutation is the one to read twice.  Saying "the two agree
everywhere" always makes the identical case look right, and tells somebody
comparing two epochs of a survey that nothing changed when something did.
A message that is only ever reassuring is worse than no message.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('the widen made silent again, so no difference reads as a band of one',
     '    if (!(m > 0.0)) {\n'
     '        a->vmin = -1.0;\n'
     '        a->vmax = 1.0;\n'
     '        return 1;\n'
     '    }',
     '    if (!(m > 0.0)) m = 1.0;'),

    ('the agreement claimed whatever the data does',
     '        if (flat)',
     '        if (1)'),

    ('the agreement never claimed, whatever the data does',
     '        if (flat)',
     '        if (0)'),

    ('a scale of no width, so a difference of nothing paints nothing',
     '        a->vmin = -1.0;\n'
     '        a->vmax = 1.0;',
     '        a->vmin = 0.0;\n'
     '        a->vmax = 0.0;'),
]
