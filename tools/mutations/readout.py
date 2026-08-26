"""draw.c -- the two halves of one status line.

A readout is a place and a number, and they have to describe the same cell.
Each of these makes one half disagree with the other in a way that still
produces a plausible-looking line: the right kind of number, in the right
units, near enough to the right place that only a comparison against the
data can tell.

The first is the behaviour this replaced, so a run of this file is also the
evidence that the replacement was worth making.
"""

MUTATIONS = [
    # What it did before: the coordinate followed the cursor, sub-pixel, while
    # the value came from the sample the pixel drew.
    ('the coordinate follows the cursor instead of the sample',
     '''    if (!sc_raster_vector(probe->raster)) {
        double n = (double)((int64_t)1 << level);
        rx = ((double)lx + 0.5) * n;
        ry = ((double)ly + 0.5) * n;
    }
''', ''),

    # The sample's corner rather than its centre: half a cell out, in the
    # right direction, which is the error least likely to look wrong.
    ('the coordinate names the sample corner, not its centre',
     '        rx = ((double)lx + 0.5) * n;\n',
     '        rx = ((double)lx) * n;\n'),

    ('the coordinate names the sample corner in y',
     '        ry = ((double)ly + 0.5) * n;\n',
     '        ry = ((double)ly) * n;\n'),

    # Level ignored: right at full resolution, wrong by a factor of two per
    # level everywhere else -- which is the half of the zoom range a test
    # that only ever looks at 1:1 would miss.
    ('the coordinate forgets the pyramid level',
     '        double n = (double)((int64_t)1 << level);\n',
     '        double n = 1.0;\n'),

    # The renderer samples pixel centres; asking for the sample under the
    # cursor's exact position instead puts the number beside a neighbour of
    # the cell that was drawn.
    ('the value comes from the point, not the pixel it is in',
     '        lx = (int64_t)floor(ox + floor(sxp) * step_x);\n',
     '        lx = (int64_t)floor(ox + sxp * step_x);\n'),

    ('the value comes from the point in y',
     '        ly = (int64_t)floor(oy + floor(syp) * step_y);\n',
     '        ly = (int64_t)floor(oy + syp * step_y);\n'),
]
