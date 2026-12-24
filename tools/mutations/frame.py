"""frame.c -- the local survey frame: an origin and a rotation."""
SOURCE = 'src/geo/frame.c'
MUTATIONS = [
    # The angle kept and never applied, which is the fault a state-only
    # test cannot see: :frame rot 30 answers "frame turned 30", the
    # field reads 30, and the grid on screen is as square as it was.
    # This project has been caught by that shape before -- a confident
    # answer over an unchanged picture is how somebody concludes a
    # setting is broken.
    ('the angle remembered and never turned',
     '    f->cs  = cos(r * DEG);',
     '    f->cs  = 1.0;'),

    ('the same, from the other half of the rotation',
     '    f->sn  = sin(r * DEG);',
     '    f->sn  = 0.0;'),

    ('the rotation turned the wrong way going in',
     '''    *lx =  dx * f->cs + dy * f->sn;
    *ly = -dx * f->sn + dy * f->cs;''',
     '''    *lx = dx * f->cs - dy * f->sn;
    *ly = dx * f->sn + dy * f->cs;'''),
    ('the rotation turned the wrong way coming back',
     '''    *x = f->x0 + lx * f->cs - ly * f->sn;
    *y = f->y0 + lx * f->sn + ly * f->cs;''',
     '''    *x = f->x0 + lx * f->cs + ly * f->sn;
    *y = f->y0 - lx * f->sn + ly * f->cs;'''),
    ('the origin not subtracted',
     '''    dx = x - f->x0;
    dy = y - f->y0;''',
     '''    dx = x;
    dy = y;'''),
    ('a grid north bearing taken as a frame rotation',
     'gty_frame_set(f, x0, y0, -bearing);',
     'gty_frame_set(f, x0, y0, bearing);'),
    ('the rotation not wrapped into -180..180',
     '''    if (r <= -180.0) r += 360.0;
    if (r >   180.0) r -= 360.0;''',
     '    (void)0;'),
    ('a frame that is off still moves the coordinates',
     'if (!f->on) { *lx = x; *ly = y; return; }',
     '(void)0;',
     'gty_frame_none zeroes the origin and sets cs/sn to 1/0, so the general '
     'path computes the identity anyway and no input can tell the two apart. '
     'The early return says what is meant and costs a branch; it is the only '
     'thing that would still be right if a frame could ever be turned off '
     'without being cleared'),
]
