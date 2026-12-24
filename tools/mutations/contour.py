"""overlay.c -- contours, and the ways a curve becomes a staircase again.

The lines march samples, not pixels: a level is found where it crosses
between one reading and the next, and the crossings are joined.  Every
mutation here is a way of quietly going back to what was there before --
a crossing snapped to a corner, a curve drawn where there is no room for
one, a line guessed across a hole -- and each of them produces a picture
that still looks like contours from a distance, which is why they are
worth a check rather than an eye.
"""
SOURCE = 'src/render/overlay.c'
MUTATIONS = [
    ('the crossing snapped to the cell corner instead of interpolated',
     '    return (level - a) / d;',
     '    return 0.0;'),

    ('drawn however far out the view is',
     '''        if (stepx * px < (double)GTY_CONTOUR_MIN_PX ||
            stepy * px < (double)GTY_CONTOUR_MIN_PX)
            return -2;''',
     '        (void)px;'),

    ('the threshold measured on the framebuffer rather than the screen',
     '        double px = c->pixel_scale > 0.0 ? c->pixel_scale : 1.0;',
     '        double px = 1.0;'),

    ('the lattice stopped at the sample centers, leaving a blank margin',
     '''    for (j = -1; j < nj; j++) {''',
     '''    for (j = 0; j < nj; j++) {'''),

    ('a cell with a hole in it contoured anyway',
     '            if (a != a || b != b || d != d || e != e) continue;',
     '            if (0) continue;'),

    # Expected to survive, and kept so a later run does not report it as a
    # gap for ever.  It was added believing the half-open range is what
    # stops a level on a shared edge being drawn by both cells; it is not.
    # The level at floor() is at or below every corner of the cell, so all
    # four count as above it, the code is 15, and the case statement skips
    # it as a full cell.  Dropping the +1 costs one wasted iteration per
    # cell and changes no pixel.  Left here because the belief was worth
    # recording as wrong: the guard that matters is code == 15.
    ('the levels closed at both ends, so a shared edge is drawn twice',
     '''            kmin = floor((cmin - c->base) / c->interval) + 1.0;''',
     '''            kmin = floor((cmin - c->base) / c->interval);'''),

    ('a segment shorter than a pixel dropped, so a curve breaks up',
     '    if (steps < 1) steps = 1;',
     '    if (steps < 1) return;'),
]
