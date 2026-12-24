"""draw.c -- --print crs, extent and region: answers shaped as arguments.

Each is one line that goes straight into another program's command line --
`cs2cs $(geotty --print crs f) EPSG:4326`, `gdalwarp -te $(geotty --print region
day2.geotty)` -- so the shape is the whole contract.  A wrong order is not a
formatting slip: -te with ymin and xmax exchanged is a different box, cut
without complaint.

VERIFY because the checks that pin these shapes are in exitcheck.ps1, where
they run against geotty.exe the way a script would.
"""
SOURCE = 'src/app/draw.c'
VERIFY = 'tools\exitcheck.ps1'
MUTATIONS = [
    # xmin ymin xmax ymax is what -te and -spat take.  The order info prints
    # them in -- both x, then both y -- is the natural mistake.
    ('the extent in the order info prints it',
     '''        gty_buf_printf(out, "%.15g %.15g %.15g %.15g\\n",
                      e.xmin, e.ymin, e.xmax, e.ymax);''',
     '''        gty_buf_printf(out, "%.15g %.15g %.15g %.15g\\n",
                      e.xmin, e.xmax, e.ymin, e.ymax);'''),

    # A box has no direction, and the corners are wherever the drag started
    # and stopped.  Unsorted, a box drawn up and to the left comes out with
    # max before min.
    ('the box as it was dragged rather than sorted',
     '''                      ax < cx ? ax : cx, ay < cy ? ay : cy,
                      ax < cx ? cx : ax, ay < cy ? cy : ay);''',
     '''                      ax, ay, cx, cy);'''),

    # Two ends of a line are not an extent, and four numbers from one would
    # crop to a sliver with nothing to say why.
    ('a line answered as though it were a box',
     '        if (a->mode != GTY_MODE_REGION) {',
     '        if (!GTY_SELECTING(a)) {'),

    # none is a word so that it cannot be taken for a system.
    ('no system answered with an empty line',
     '''            gty_buf_printf(out, "%s\\n", r->crs[0] ? r->crs : "none");''',
     '''            gty_buf_printf(out, "%s\\n", r->crs);'''),

    # The code and nothing else: a script hands this line to cs2cs whole.
    ('the system answered with its name after it',
     '''        if (strncmp(r->crs, "EPSG:", 5) == 0)
            gty_buf_printf(out, "%s\\n", r->crs);''',
     '''        if (strncmp(r->crs, "EPSG:", 5) == 0)
            gty_buf_printf(out, "%s  --  %s\\n", r->crs, a->proj.name);'''),
]
