"""draw.c -- the reservation is decided here, and only while the bar is there.

gty_draw_grid takes a number of reserved rows and keeps out of them; this file
is what works out the number.  Both halves are the fix.  Passing nothing puts
the fragment back with the render layer still correct, and passing the rows
whether or not a bar is coming throws away every low label on a picture that
had no bar to protect -- which is the shape a fix-by-deletion takes, and it
looks identical to a working one if the only question asked is whether the
fragment is gone.

The condition is the bar's own suppression conditions repeated, which is a
duplication and a deliberate one: the alternative is a flag set by the code
that draws the bar and read by the code that draws the grid, and the grid is
drawn first.  If a fourth reason to suppress the bar is ever added, both
sites need it, and the test will say so.
"""
SOURCE = 'src/app/draw.c'
MUTATIONS = [
    ('nothing reserved, so the label lands in the bar again',
     '                             ? gty_render_colorbar_rows(&a->img, 1) : 0;',
     '                             ? 0 : 0;'),

    ('reserved whether or not a bar is coming',
     '        g.reserve_bottom = a->colorbar && !a->ternary &&',
     '        g.reserve_bottom = 1 || a->colorbar || !a->ternary ||'),
]
