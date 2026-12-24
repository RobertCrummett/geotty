"""render.c -- a line with no length yet is one reading, not two.

A line begins with its far end on its near one.  That is exactly what
pressing V gives you, so the first status line anybody sees after pressing
the key read

    -- LINE --  0 samples, 0 m  min -93.902  mean -93.902  max -93.902  n=2

-- a length of nothing beside a count of two.  The sampler was asked for two
points and read the same one twice, because region_measure floored `want` at
two and gty_render_sample_line refused anything below two to keep its own
division by n - 1 safe.

The region has answered "0x0 ... n=1" for the same gesture since it was
written.  So this is the rule applied in one place and not the other, and
the two selections disagreed about one point on the same status line.

Nothing needed the floor.  draw_profile asks for its own points, one per
screen column, and returns without drawing below two of them: there is no
profile of a point and it already knew that.  The division is guarded here,
where the division is.

The floor in region_measure is gone rather than lowered.  Lowering it to one
was the first correction and it was unreachable -- want is (int)(len + 1.5)
and len is a distance, so it is one already -- which a mutation said by
surviving.  A guard that cannot fire is not a safety net, it is a second
place to read.

Found pressing V on the Eagle magnetics and reading the status line, while
walking the degenerate cases of :line: both ends equal, both ends off the
raster, a line longer than the survey.  This is the one that is not an edge
case at all, because it is the state the mode starts in.

The second mutation is the one that would look right: sampling a point twice
gives the same statistics -- same min, same mean, same max -- and only the
count betrays it.  That is why the test compares the line's count against
the region's rather than checking the numbers.
"""
SOURCE = 'src/render/render.c'
MUTATIONS = [
    ('a point refused again, so a line that has not moved has no readings',
     '    if (n < 1) return 0;',
     '    if (n < 2) return 0;'),

    ('the division left unguarded, so one point is read as two',
     '        double  t = n > 1 ? (double)i / (n - 1) : 0.0;',
     '        double  t = (double)i / (n - 1);'),
]
