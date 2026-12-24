"""session.c -- equal-area is measured, so it is written last.

Every other line in a session file declares something.  `spread equal`
does not: it builds a 256-entry ramp from the values on screen and the
range in force at the moment it is asked, and then stays, which is what
keeps the colors still while you pan.  Written up with the other
per-dataset settings it landed before `auto`, before `range` and before
the view, so a reload measured against a range and a place the file was
not describing.

Measured on 22103_mag_a1.gdb band 24, coolwarm, at 4:1 over 440000
4178000 in a 900x650 render: the saved picture had structure across the
whole ramp (58,281 bytes) and reloaded flat blue (34,586).  :spread
answered "equal" throughout -- the setting round-tripped and only its
table did not, which is why nothing on screen said so.

spread log needs none of this and stays where it was: gty_render_tf_log is
a function of the decade count alone, with no range and no data in it, so
it round-trips wherever it is written.
"""
SOURCE = 'src/app/session.c'
MUTATIONS = [
    ('the equal-area line dropped, so only the word would have carried',
     '        if (a->ds[cur].dist == GTY_DIST_EQUAL || a->equal_pending)\n'
     '            gty_buf_printf(out, "spread equal\\n");',
     '        if (0 && (a->ds[cur].dist == GTY_DIST_EQUAL || a->equal_pending))\n'
     '            gty_buf_printf(out, "spread equal\\n");'),

    ('written back up with the settings, which is where it was wrong',
     '        if (d->dist == GTY_DIST_LOG)   gty_buf_printf(out, "spread log\\n");',
     '        if (d->dist == GTY_DIST_LOG)   gty_buf_printf(out, "spread log\\n");\n'
     '        if (d->dist == GTY_DIST_EQUAL) gty_buf_printf(out, "spread equal\\n");'),

    ('the view not restated after switching datasets to measure one',
     '            gty_buf_printf(out, "ds %d\\n", cur + 1);\n'
     '            emit_where(out, a);',
     '            gty_buf_printf(out, "ds %d\\n", cur + 1);',
     'No test opens two datasets where the one that is not current carries '
     'an equal-area spread, so this branch is exercised by nothing.  A '
     'fixture for it needs two rasters of the same ground whose '
     'geotransforms differ enough for the relink to move the view, which is '
     'a larger fixture than the branch is worth today.  Named here so the '
     'gap is on the record rather than implied by a suite that passes.'),
]
