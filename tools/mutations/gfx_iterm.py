"""gfx_iterm.c -- the OSC 1337 wrapper round a PNG.

iterm is the backend the automatic choice lands on under WezTerm, and it is
the only image protocol with a route through ConPTY -- which forward
unrecognized OSC and drops unrecognized DCS and APC.  So this file is how the
pixels reach a screen on one of the three supported terminals.

The PNG inside it was already checked twice: by a reference implementation in
the suite and by zlib through tools\\pngcheck.py.  The wrapper was checked by
nothing.  gtybench --png calls gty_png_encode_paletted directly, so the whole
path from iterm_draw outward -- the framing, the base64, and the size= field
a terminal uses to know where the payload ends -- had no test at all.

test_iterm_frame now takes the sequence apart against the protocol and decodes
the payload with a base64 decoder written against RFC 4648 rather than against
gty_base64_encode, then requires the bytes to be the PNG of those same pixels.
These are the mutations that shape asks of it.
"""
SOURCE = 'src/terminal/gfx_iterm.c'
MUTATIONS = [
    # size= is the one number a terminal reads to know where the image ends.
    # Wrong, the terminal truncates the picture or waits for bytes that never
    # come -- and every structural assertion about this sequence still holds.
    ('the declared size longer than the payload',
     '                  t->png.len);',
     '                  t->png.len + 1);'),

    # The base64 length.  Short by one and the last pixel bytes are lost;
    # this is the kind of fault that draws a picture missing its final row.
    ('one base64 character short',
     '    gty_buf_append(out, t->b64, enc);',
     '    gty_buf_append(out, t->b64, enc - 1);'),

    # Cells, not pixels, and the two are not interchangeable: the sequence
    # says width=N with no unit, which this protocol reads as cells.  Sending
    # the pixel count makes the terminal scale the frame into a box of that
    # many *cells*, which is twenty times too large.
    ('the box given in pixels where the protocol reads cells',
     '''                  t->cols > 0 ? t->cols : 1, t->rows > 0 ? t->rows : 1,''',
     '''                  t->cols > 0 ? t->cols * g->cell_w : 1,
                  t->rows > 0 ? t->rows * g->cell_h : 1,'''),

    # width and height swapped.  A square frame survives it and nothing else
    # does -- the same shape as the sixel raster attributes, which survived
    # the whole suite until the decoder was made to read them.
    ('the cell box given height before width',
     '''                  t->cols > 0 ? t->cols : 1, t->rows > 0 ? t->rows : 1,''',
     '''                  t->rows > 0 ? t->rows : 1, t->cols > 0 ? t->cols : 1,'''),

    # preserveAspectRatio=0 is what makes the frame's own dimensions and the
    # cell box meet exactly.  At 1 the terminal letterboxes the picture inside
    # the box and the image no longer covers the cells the viewer reserved.
    ('the aspect ratio preserved, so the frame no longer fills its box',
     '"preserveAspectRatio=0;doNotMoveCursor=1;size=%zu:",',
     '"preserveAspectRatio=1;doNotMoveCursor=1;size=%zu:",'),

    # The payload is a PNG file, not raw pixels.  Falling straight to
    # truecolor still draws, and costs three bytes a pixel where one would
    # do -- the difference the log line exists to explain.
    ('the palette never tried, so every frame is truecolor',
     '    if (gty_png_encode_paletted(&t->png, rgb, w, h) == 0) {',
     '    if (0 && gty_png_encode_paletted(&t->png, rgb, w, h) == 0) {'),
]
