"""draw.c -- changing backend must not change the ground on screen.

The window is the same size on the desk whichever backend is drawing into it,
so the ground under one character cell has to survive a `:gfx`.  What makes
that easy to get wrong is that `scale` is per *screen pixel*, and a screen
pixel is a whole cell under ansi and a quarter of one under quadrant.
"""
MUTATIONS = [
    ('the scale left alone across a backend change',
     '''    if (a->fb_cell_w > 0 && a->gfx->cell_w > 0 &&
        a->gfx->cell_w != a->fb_cell_w)
        a->view.scale *= (double)a->fb_cell_w / (double)a->gfx->cell_w;''',
     ''''''),
    ('the ratio the wrong way up',
     'a->view.scale *= (double)a->fb_cell_w / (double)a->gfx->cell_w;',
     'a->view.scale *= (double)a->gfx->cell_w / (double)a->fb_cell_w;'),
    # cell_h and cell_w differ on every backend but iterm and sixel, and the
    # ratio between two backends' heights is not the ratio between their
    # widths -- ansi is 1x2 and quadrant 2x2, so the heights are equal and
    # only the widths move.
    ('measured against the cell height instead of its width',
     'a->view.scale *= (double)a->fb_cell_w / (double)a->gfx->cell_w;',
     'a->view.scale *= (double)a->fb_cell_w / (double)a->gfx->cell_h;'),
    ('the remembered cell width never updated, so it compounds',
     '''        a->view.scale *= (double)a->fb_cell_w / (double)a->gfx->cell_w;
    a->fb_cell_w = a->gfx->cell_w;''',
     '''        a->view.scale *= (double)a->fb_cell_w / (double)a->gfx->cell_w;'''),
    # The guard is what makes calling this from two places cheap; without it
    # every frame relayouts, which refits a view the user had zoomed.
    ('no guard, so every frame lays the view out again',
     '    if (w == a->fb_w && h == a->fb_h) return;',
     '    if (0) return;'),
]
