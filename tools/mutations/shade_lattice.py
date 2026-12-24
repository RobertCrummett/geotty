"""hillshade.c -- the shading steps where the data steps.

Reported from use: "hillshade does not overlap precisely with the underlying
grid, visually apparent as a slight offset between edges of the grid".

A sample is not a whole number of framebuffer pixels wide.  The gradient was
differenced over a fixed integer number of pixels, ceil'd from the zoom, so
at 5.56 pixels to the sample the shade stepped on a lattice of 6 while the
colors stepped on 5.56.  The two beat against each other and every sample
edge carried a one-pixel rim of its neighbor's shade -- over a frame, a
dark mesh laid on the picture.  Measured on eagle_residualmag.ers at
400x300, shade edges not on the sample lattice, over forty rows:

    px/sample   before   after
    8.00        11/59    0/1789
    5.56        72/127   0/2548
    3.70        87/159   0/3801
    2.50       194/301   0/5331

The eight-pixel row is worth reading twice: even at a whole number of pixels
per sample the old code was wrong at the edge of the frame, where a
one-sided difference divided by a distance that shrank pixel by pixel and
the shading fanned out inside the last sample.

The taps are the pixels carrying the samples either side, and the base is
the pixel carrying this sample -- so the gradient is a function of which
sample the pixel is in and of nothing else.

They are a table, one entry per column and one question per row, because
they depend on the pixel's coordinate along one axis and on nothing else.
Asked per pixel they cost 94 ms of a 1600x1000 frame against 23 for the
arithmetic they replaced -- each answer carries a divide, and there are six
per pixel.  From the table it is 23.4 to 23.9 against a measured 23.1 to
23.3 baseline, so correcting the lattice is free to within two per cent.

The first mutation is the old arithmetic, put back.  It is the one that
matters: everything else here is a way of arriving at the same picture by a
different mistake.

The last is the only one the lattice cannot witness.  Zoomed out there is no
block to be constant on, and letting the forward tap fall back onto the
pixel it came from turns the central difference into a backward one -- still
a gradient, still smooth, and half a pixel out.  It is caught by symmetry
instead: a field symmetric about a column has no gradient on that column,
and a backward difference says it has one.  Its mirror image, a guard on the
backward tap, is not a mutation because it is not code: the sample behind
sits at i - (f + 0.5)/step and cannot reach i for any positive step, so the
symmetrical-looking line was deleted rather than tested.
"""
SOURCE = 'src/render/hillshade.c'
MUTATIONS = [
    ('the old fixed pixel distance, so the two lattices beat again',
     '    center = (double)(gty_render_sample_at(origin, step, i) + away) + 0.5;\n'
     '    n = (int)floor((center - origin) / step);',
     '    (void)center;\n'
     '    n = i + away * (int)(step > 0.0 ? ceil(1.0 / step) : 1.0);'),

    ("the sample's edge taken for its middle, so a tap lands on a boundary",
     '    center = (double)(gty_render_sample_at(origin, step, i) + away) + 0.5;',
     '    center = (double)(gty_render_sample_at(origin, step, i) + away);'),

    ('the gradient asked of the pixel rather than of its sample',
     '    x = tx->c;\n'
     '    y = ty->c;',
     '    ;'),

    ('the distance assumed rather than measured, so a wide sample is a cliff',
     '    if (n0 && n1)  dcol = ((double)b - (double)a) / (double)(tx->hi - tx->lo);',
     '    if (n0 && n1)  dcol = ((double)b - (double)a) / 2.0;'),

    ('one column of taps used for the whole frame',
     '            if (!grad_at(v, w, h, x, y, &tx[x], &ty, L, &ge, &gn))',
     '            if (!grad_at(v, w, h, x, y, &tx[0], &ty, L, &ge, &gn))'),

    ('a tap allowed to land back on the pixel it came from',
     '    if (away > 0 && n < i + 1) n = i + 1;',
     '    ;'),
]
