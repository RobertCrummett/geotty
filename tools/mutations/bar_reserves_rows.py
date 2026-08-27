"""overlay.c, render.c -- a grid label does not go where the bar is going.

The bar is drawn after the grid and over it, and its own two numbers sit in a
text row under the ramp.  A northing label is written where its line crosses
the left edge, so a line low enough put a coordinate into that same row,
beside the bar's number and then partly under it: "7155000" came out as "71"
against "-155.3".  A fragment of a coordinate reads as a different
coordinate, which is worse than showing it or leaving it out.

Found by eye rather than by a check -- eagle_residualmag.ers at 900x650 with
a 5 km grid, a hillshade and the bar on -- and only after the same figure had
been rendered a dozen times to prove it was reproducible across workers,
backends and cache sizes.  Every one of those renders had the fragment in it.

The grid gives way, as the distribution overlay already gives way to the
profile: the bar is the picture's one legend, a label is one of several, and
the line is still drawn either way, so the spacing of its neighbours says
what the missing number would have said.

These two are what "give way" could stop meaning here.  The wiring is a
separate file -- bar_reserve_wired.py -- and so is the count the wiring asks
for, in bar_rows_counted.py, because each is a different source file and each
can go wrong on its own while the other two stay right.

The mutation worth naming for not being here: reserving unconditionally in
this file is not one.  With no bar the reservation is zero, and "at + 8 <
img->h - 0" is exactly the guard grid_label already applies to itself, so the
picture would not change.  The version of that mutation that means something
is in the wiring file, where the reservation is decided.
"""
SOURCE = 'src/render/overlay.c'
MUTATIONS = [
    ('the reservation ignored, so the fragment comes back',
     '            if (cross_at(sx0, sy0, sx1, sy1, 3.0, &at) &&\n'
     '                (g->reserve_bottom <= 0 ||\n'
     '                 at + 8.0 < img->h - g->reserve_bottom))',
     '            if (cross_at(sx0, sy0, sx1, sy1, 3.0, &at))'),

    ('the whole glyph no longer required to clear the bar',
     '                 at + 8.0 < img->h - g->reserve_bottom))',
     '                 at < img->h - g->reserve_bottom))'),
]
