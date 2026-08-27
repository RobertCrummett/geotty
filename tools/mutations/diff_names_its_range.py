"""draw.c -- a difference's line describes the difference.

A difference is drawn with a borrowed range and a borrowed colormap --
symmetric about zero, diverging -- and the file's own two go into its slot
so that turning the difference off puts them back.  That is right, and it
made the status line's range-and-colormap field describe the file while the
picture came from something else.

Measured on eagle_rad_equiv_th minus eagle_rad_equiv_u, both in ppm:

    line   ...  = 5.29035 - 6.66238 = -1.37204   [3.847,23.89] viridis
    bar    -5.211 to 5.211, blue-white-red
    :range -4.99562 .. 4.99562

Three numbers for one picture, two of them the file's, and a colormap name
that was not the one on screen.

The name field beside it has known about a difference since it was written
-- it says "th.ers - u.ers" rather than naming one of them -- and this one
had not been told.  The third mutation is the one that matters: reading the
live set for every mode fixes the difference and breaks the swipe, which
draws each side through its own colours and answers for the side the cursor
is on.

The anchors carry the comment's first line as well as the condition,
because `a->diff && a->nds > 1` is also how the name field asks the same
question a few lines up, and mutcheck reported the shorter form as matching
two places rather than letting it mutate the wrong one.
"""
SOURCE = 'src/app/draw.c'
MUTATIONS = [
    ("the file's range again, over a picture drawn from another",
     '    else if (a->diff && a->nds > 1)\n'
     '        /* A difference is drawn with a borrowed range and a borrowed',
     '    else if (0 && a->diff && a->nds > 1)\n'
     '        /* A difference is drawn with a borrowed range and a borrowed'),

    ("the difference given the file's colormap name",
     '        field_add(&fs, 5, "[%.4g,%.4g] %s%s", a->vmin, a->vmax,\n'
     '                  a->cmap->name, a->invert ? "!" : "");',
     '        field_add(&fs, 5, "[%.4g,%.4g] %s%s", a->vmin, a->vmax,\n'
     '                  probe->cmap->name, probe->invert ? "!" : "");'),

    ('the live set read in every mode, which takes the swipe with it',
     '    else if (a->diff && a->nds > 1)\n'
     '        /* A difference is drawn with a borrowed range and a borrowed',
     '    else if (a->nds > 1)\n'
     '        /* A difference is drawn with a borrowed range and a borrowed'),
]
