"""gfx_text.c -- the two colours a character cell gets drawn in.

Six subpixels, two colours, one shape.  Which two and which shape is a
partition problem, and the answer is checked against an exhaustive search
over every partition, so there is a right answer rather than a plausible
one.  These are the ways of getting it slightly wrong that still produce a
picture -- the right kind of colours, in the right places, with a few cells
drawing their boundary a subpixel from where the data puts it.
"""

MUTATIONS = [
    # The bug this actually had, briefly.  The quantity to maximise is a sum
    # of two fractions, and each candidate's denominator is different, so
    # comparing the numerators alone is not a comparison.  It chose a worse
    # cut than the heuristic it replaced on 376 cells.
    ('the cut compared without its denominator',
     '            if (bestden == 0 || num * bestden > bestnum * den) {\n',
     '            if (bestden == 0 || num > bestnum) {\n'),

    # Cutting an unsorted list is not cutting along the axis at all: the
    # groups stop being contiguous and the search no longer covers the
    # partitions that matter.
    ('the subpixels not sorted along the axis',
     '''    for (i = 1; i < n; i++) {          /* insertion sort; n is four or six */
        int key = order[i];
        for (j = i - 1; j >= 0 && proj[order[j]] > proj[key]; j--)
            order[j + 1] = order[j];
        order[j + 1] = key;
    }
''', ''),

    # A fixed grey axis instead of the one through the two most distant
    # colours.  Plausible -- it is what sorting "by brightness" means -- and
    # wrong wherever a colormap turns a corner, which is where two hues are
    # equally bright.
    ('sorted by brightness rather than along the cell own axis',
     '    for (k = 0; k < 3; k++) ax[k] = (int)px[ib][k] - (int)px[ia][k];\n',
     '    for (k = 0; k < 3; k++) ax[k] = 1;\n'),

    # Truncating instead of rounding each group's mean.  Half a level per
    # channel, which is invisible on its own and is still a cell drawn worse
    # than it could have been.
    ('the group means truncated instead of rounded',
     '''        for (g = 0; g < 2; g++)
            for (k = 0; k < 3; k++)
                mean[g][k] = (sum[g][k] + cnt[g] / 2) / cnt[g];

        /* The brighter group is the foreground''',
     '''        for (g = 0; g < 2; g++)
            for (k = 0; k < 3; k++)
                mean[g][k] = sum[g][k] / cnt[g];

        /* The brighter group is the foreground'''),

    # The near-uniform shortcut widened until it swallows cells that have a
    # real edge in them.  This is the one that would flatten detail rather
    # than misplace it.
    ('the one-colour shortcut taken far too often',
     '    if (far <= 12) {\n',
     '    if (far <= 2000) {\n'),

    # Which group is called the foreground looks like a naming choice -- the
    # glyph inverts with it and the cell is the same two colours in the same
    # places.  It was written down here as an expected survivor for exactly
    # that reason and it is not one: the rule keeps a given pair of colours
    # landing the same way round, so inverting it breaks the SGR runs, and
    # what notices is the check on how many bytes a frame costs.
    ('the foreground taken as the darker group',
     '            hi = lum_of(m0) >= lum_of(m1) ? 0 : 1;\n',
     '            hi = lum_of(m0) >= lum_of(m1) ? 1 : 0;\n'),
]
