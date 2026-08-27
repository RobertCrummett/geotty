"""render.c -- how many rows the colour bar takes, asked rather than guessed.

draw.c needs the height of the bar before the bar is drawn, so that the grid
can keep out of it.  Guessing it would have been a second copy of geometry
that already changes with the framebuffer -- the bar drops its labels
entirely below a certain height, and its text scale steps at 400 and 900
pixels of width -- so the bar answers for itself.

An undercount is the interesting failure, and it is invisible to the obvious
test.  If this forgets the text row, draw.c reserves the ramp alone, the
label comes back beside the bar's numbers, and a test that took its
comparison window from this same function would move the window down with
the fault and see nothing.  So test_core checks the answer against the
picture the bar actually draws: the first row it touches has to be inside
the band, and the band must not be much bigger than the bar.
"""
SOURCE = 'src/render/render.c'
MUTATIONS = [
    ('the text row forgotten, so the label returns beside the numbers',
     '    return labels ? pad + GLYPH_H * tscale + 2 * tscale + bh + 1\n'
     '                  : pad + bh + 1;',
     '    return pad + bh + 1;'),

    ('a third of the frame reserved, which loses labels that were fine',
     '    return labels ? pad + GLYPH_H * tscale + 2 * tscale + bh + 1\n'
     '                  : pad + bh + 1;',
     '    return img->h / 3;'),
]
