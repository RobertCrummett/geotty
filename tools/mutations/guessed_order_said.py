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

Nothing in the file can settle the order, so the wrong one is still wrong
until somebody says otherwise -- and now they can.  This message used to
end at the symptom because there was no remedy to name; it names :swapxy,
and the third mutation below is that offer going missing.  A warning whose
only advice is to go and use another program is a warning people stop
reading.

Exactly one file in the tree says it: africa.ast.  The other nine
delimited surveys and the shapefile stay silent, which is the second
mutation below -- a note on every survey means nothing at all.

And it stops once the offer has been taken.  Repeating it to somebody who
has just used :swapxy reads as though the command did not work, which is
the fourth.

Said after the pyramid advice so that a file earning both shows this one:
a pyramid changes how long a frame takes, this changes whether the picture
is the survey.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('the guess never said, which is where this started',
     '        if (v && v->order_guessed && !v->swapped)\n'
     '            status(a, "x and y were guessed; :swapxy if the survey is on "\n'
     '                      "its side");',
     '        if (0 && v && v->order_guessed && !v->swapped)\n'
     '            status(a, "x and y were guessed; :swapxy if the survey is on "\n'
     '                      "its side");'),

    ('said about every survey, which says nothing about any of them',
     '        if (v && v->order_guessed && !v->swapped)\n'
     '            status(a, "x and y were guessed; :swapxy if the survey is on "\n'
     '                      "its side");',
     '        if (v)\n'
     '            status(a, "x and y were guessed; :swapxy if the survey is on "\n'
     '                      "its side");'),

    ('the symptom named and the remedy not, which is where this was',
     '            status(a, "x and y were guessed; :swapxy if the survey is on "\n'
     '                      "its side");',
     '            status(a, "x and y were guessed; if the survey is on its "\n'
     '                      "side, they are swapped");'),

    ('the offer repeated to somebody who has already taken it',
     '        if (v && v->order_guessed && !v->swapped)',
     '        if (v && v->order_guessed)'),
]
