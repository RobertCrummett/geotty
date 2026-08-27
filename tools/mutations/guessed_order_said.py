"""app.c, xyz.c -- a guessed coordinate order is said when the file opens.

A delimited file with no header, whose two coordinate columns both fit
inside ninety degrees, cannot be told apart by anything in it.  pick_xy
says so at length and takes the file's own order.  That is a guess, and it
was said only in :info -- the one place somebody who does not already
suspect a problem will not look.

Measured on data/south_africa, the 1986 Southern Africa gravity survey.
africa.xyz has a header and draws the coastline of South Africa, Namibia
and Botswana out of 14,559 stations.  africa.ast is the same stations as
fixed-width text with no header, and draws the country on its side in the
Atlantic off Morocco.  Both looked equally confident; the extent is the
only tell, and only to somebody who already knows where the survey is.

The wrong one is still wrong -- nothing in the file can settle the order,
and there is no command that reorders columns, so inventing a remedy to
name would be worse than the silence it replaces.  What changed is that it
says which of the two it is.

Exactly one file in the tree says it: africa.ast.  The other nine
delimited surveys and the shapefile stay silent, which is the second
mutation below -- a note on every survey means nothing at all.

Said after the pyramid advice so that a file earning both shows this one:
a pyramid changes how long a frame takes, this changes whether the picture
is the survey.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('the guess never said, which is where this started',
     '        if (v && v->order_guessed)\n'
     '            status(a, "x and y were guessed; if the survey is on its side, "\n'
     '                      "they are swapped");',
     '        if (0 && v && v->order_guessed)\n'
     '            status(a, "x and y were guessed; if the survey is on its side, "\n'
     '                      "they are swapped");'),

    ('said about every survey, which says nothing about any of them',
     '        if (v && v->order_guessed)\n'
     '            status(a, "x and y were guessed; if the survey is on its side, "\n'
     '                      "they are swapped");',
     '        if (v)\n'
     '            status(a, "x and y were guessed; if the survey is on its side, "\n'
     '                      "they are swapped");'),
]
