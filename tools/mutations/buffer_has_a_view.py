"""buffer.c -- a buffer opened by :edit has a window to look through.

reset_workspace memsets the view, and gty_app_open was the only place that
ever built one, so a buffer opened by :edit or :e had scale 0 and a center
of 0,0 until something drew a frame.

Interactively something does, one frame later, and the buffer looks right
-- which is why this survived: draw_frame sizes the framebuffer from the
terminal and gty_view_resize follows it.  The one-shot paths never get that
frame.  On the Eagle survey:

    geotty mag.ers --cmd "edit k.ers" --render fig.png --size 900x650
        wrote a PNG one pixel across, because the framebuffer is sized
        from the view and the view was nothing

    geotty mag.ers --cmd "edit k.ers|auto 2 98"
        answered "auto: nothing visible", because the window it measures
        had no area, and :range then showed the dataset's own default

    geotty mag.ers --cmd "edit k.ers" --print status
        answered "L0 inf:1" at the raster's corner, reading nodata

and all three exited 0.

The size comes from the buffer being left rather than from the terminal,
so it is right in a --render, where there is no terminal to ask, and
unchanged in a session, where every buffer shares one window.  The aspect
goes with it, and the third mutation is that: fit depends on the shape of a
screen pixel, and a text backend's is nothing like square, so a fit that
forgets the aspect is a differently wrong view rather than no view at all.
"""
SOURCE = 'src/app/buffer.c'
MUTATIONS = [
    ('no view built, which is where this started',
     '    if (old->w > 0 && old->h > 0) {\n'
     '        gty_view_init(&a->view, old->w, old->h);\n'
     '        if (old->par > 0.0) gty_view_set_par(&a->view, old->par);\n'
     '        fit_view(a);\n'
     '    }',
     '    if (0 && old->w > 0 && old->h > 0) {\n'
     '        gty_view_init(&a->view, old->w, old->h);\n'
     '        if (old->par > 0.0) gty_view_set_par(&a->view, old->par);\n'
     '        fit_view(a);\n'
     '    }'),

    ('a window but no fit, so the scale stays at zero',
     '        gty_view_init(&a->view, old->w, old->h);\n'
     '        if (old->par > 0.0) gty_view_set_par(&a->view, old->par);\n'
     '        fit_view(a);',
     '        gty_view_init(&a->view, old->w, old->h);\n'
     '        if (old->par > 0.0) gty_view_set_par(&a->view, old->par);'),

    ('the pixel aspect forgotten, so the fit is for a square pixel',
     '        if (old->par > 0.0) gty_view_set_par(&a->view, old->par);\n'
     '        fit_view(a);',
     '        fit_view(a);'),
]
