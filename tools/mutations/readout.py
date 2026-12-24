"""draw.c -- the two halves of one status line.

A readout is a place and a number, and they have to describe the same cell.
Each of these makes one half disagree with the other in a way that still
produces a plausible-looking line: the right kind of number, in the right
units, near enough to the right place that only a comparison against the
data can tell.

The first is the behavior this replaced, so a run of this file is also the
evidence that the replacement was worth making.
"""
SOURCE = 'src/app/draw.c'

MUTATIONS = [
    # The selection measured only when the cursor moves, which is where it
    # was.  sample_rect draws on a coarser tile when the one it wants is
    # not resident, exactly as the renderer does and just as silently, so
    # the same box over the same data reported different statistics under
    # --workers 4 than under --workers 0 while the picture stayed
    # byte-identical: -184.02 against -183.93 on the geodawn survey.
    ('the selection never re-measured against the frame',
     '    if (GTY_SELECTING(a)) region_measure(a);',
     '    ;'),

    # And measured whether or not anything is selected, which walks a box
    # nobody drew on every frame of an ordinary pan.
    ('the selection measured when there is no selection',
     '    if (GTY_SELECTING(a)) region_measure(a);',
     '    region_measure(a);'),

    # The readout nobody aimed, back to answering for the wrong file.
    # The guard wanted probe_from_mouse, so a cursor dragged over the
    # right-hand image answered for the right-hand file and the readout
    # in the middle of the screen did not: with the divider at a tenth
    # the middle is on the right-hand image and the left-hand file's
    # number was quoted at it.
    ('the un-aimed readout answering for the wrong side of a swipe',
     '        double sx = a->probe_from_mouse ? a->probe_sx : pv.w * 0.5;',
     '        double sx = a->probe_from_mouse ? a->probe_sx : 0.0;'),

    # And a guard that always takes the other side, which would satisfy
    # the center case and break every aimed one above it.
    ('every readout answering for the far side',
     '        if (a->swipe && a->nds > 1 && sx >= swipe_column(a, pv.w)) {',
     '        if (a->swipe && a->nds > 1) {'),

    # The status line's rounding handed to a script.  This is the
    # behavior that was there until it was measured against real survey
    # data: a magnetic reading of 48439.6641 came out of --print value as
    # 48439.7, and nothing said so because both are valid numbers.
    ('a script given the number the status line drew',
     '            gty_buf_printf(out, "%.9g\\n", r.value);',
     '            gty_buf_printf(out, "%.6g\\n", r.value);'),

    # And the words, which have to stay words: a place with no reading
    # must not come back as a number a script would use as one.
    ('nothing there reported as a number',
     '        } else if (r.have_value) {',
     '        } else if (1) {'),

    ('the line the reading is on, worked out and not shown',
     '    if (ro.line >= 0) field_add(&fs, 3, "line %ld", (long)ro.line);',
     ''),

    ('a raster claiming to be on line zero',
     '''       it, which is exactly how long it went unnoticed. */
    r->line = -1;''',
     '''       it, which is exactly how long it went unnoticed. */
    r->line = 0;'''),

    # What it did before: the coordinate followed the cursor, sub-pixel, while
    # the value came from the sample the pixel drew.
    ('the coordinate follows the cursor instead of the sample',
     '''    if (!gty_raster_vector(probe->raster)) {
        double n = (double)((int64_t)1 << level);
        rx = ((double)lx + 0.5) * n;
        ry = ((double)ly + 0.5) * n;
    }
''', ''),

    # The sample's corner rather than its center: half a cell out, in the
    # right direction, which is the error least likely to look wrong.
    ('the coordinate names the sample corner, not its center',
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

    # The readout must resolve the sample exactly as the renderer does --
    # through gty_render_sample_at, nudge and all.  Doing the arithmetic
    # locally with a bare floor is the behavior that made a file differ
    # from itself on 45% of readings, and it is one refactor away from
    # coming back.
    ('the readout resolves the sample its own way',
     '    *lx = gty_render_sample_at(ox, sx, (int)floor(px));\n',
     '    *lx = (int64_t)floor(ox + floor(px) * sx);\n'),

    ('the readout resolves the sample its own way in y',
     '    *ly = gty_render_sample_at(oy, sy, (int)floor(py));\n',
     '    *ly = (int64_t)floor(oy + floor(py) * sy);\n'),
]
