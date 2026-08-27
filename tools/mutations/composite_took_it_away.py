"""draw.c -- a composite says which overlays it took away.

The hillshade and the contours are both drawn from one surface.  A ternary
composes three datasets, a stack any number, a swipe two, so all three hand
the overlay pass no value field and neither overlay is drawn.

Asking for the hillshade while one of them is on already answered
"hillshade is on but not drawn under stacked layers".  The other order said
nothing at all: a picture with relief on it lost the relief the moment
:layers arrived, and the only word on screen was "layers stacked, 3 of
them".  The contours had no answer in either direction -- :ternary refuses a
contour *dataset* by name, but a contour that is simply never asked for
refuses nothing, so `contour 25 | ternary on` reported the interval and drew
a picture with no lines on it.

Found by running the six orders on the Eagle radiometric grids and reading
--print messages.  Six commands, six confident answers, and in three of them
something visible had just been removed without a word.

Recorded in the status line rather than announced by the command, following
the two contour refusals already there -- a field present while the
condition is and gone when it is not.  Announcing it would need the sentence
in three commands and would still miss the case where the composite is
already on because a session file turned it on.

Both fields belong to the frame now and are cleared by the frame that
recomputes them.  They used to be remembered, and five places set them back
to zero -- three in the contour command, three in the grid command, one in a
buffer switch and one in undo -- because a field that outlived its own
setting would describe something no longer on.  All eight are gone: fewer
states, and the field cannot outlive anything.  The two "left behind"
mutations are those assignments put back to work, and each needs its setting
turned on and refused before it is turned off, or there is nothing stale to
leave behind.

The last mutation is the one that matters most and is the least obvious: a
field that is always present says nothing.  It is caught by the single
dataset at the end of the test, where both overlays really are drawn.
"""
SOURCE = 'src/app/draw.c'
MUTATIONS = [
    ('the shading gone with no word about it',
     '    } else if (a->shade) {',
     '    } else if (0) {'),

    ('the contours gone with no word about it',
     '    a->contour_said = a->contour && !vals ? -3 : 0;',
     '    a->contour_said = 0;'),

    ('the contour field left behind after the contours are turned off',
     '    a->contour_said = a->contour && !vals ? -3 : 0;',
     '    if (a->contour && !vals) a->contour_said = -3;'),

    ('the grid field left behind after the grid is turned off',
     '    a->grid_said = 0;\n\n    if (a->contour && vals) {',
     '\n    if (a->contour && vals) {'),

    ('the field said always, so it says nothing',
     '    if (shade_applies(a)) {\n'
     '        char sh[128];',
     '    if (0) {\n'
     '        char sh[128];'),
]
