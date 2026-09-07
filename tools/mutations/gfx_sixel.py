"""gfx_sixel.c -- the encoder that puts the picture on Windows Terminal.

Sixel is the backend the automatic choice lands on under Windows Terminal, so
this file is how most of the pixels this program draws reach a screen.  It had
no mutations, and what stands behind it is a decoder written in the test file
against the format rather than against this encoder -- which is the right
shape, and was never checked by breaking the encoder to see the decoder
notice.

Doing that found two things wrong with the test rather than with the code, and
both are written up in TESTING.md: a group that named no group, so fifty
checks were being counted under the ansi backend's name, and a
palette-overflow case whose image had exactly 256 distinct colours against a
MAXCOL of exactly 256 -- it fitted, the reduction never ran, and the decode
was never compared with anything.

The mutations below are the parts of the format a decoder written from the
specification will notice and a decoder written from this encoder would not.
"""
SOURCE = 'src/terminal/gfx_sixel.c'
MUTATIONS = [
    # Bands are six rows and the count is a ceiling.  Floored, the last
    # partial band is never emitted and the bottom of every frame whose
    # height is not a multiple of six is simply missing -- which a round trip
    # sees and a structural check on the escape sequence does not.
    #
    # Floored rather than widened: (h + 4) / 5 also fails, but by walking
    # s->idx past its end, so the suite reports an access violation rather
    # than a wrong picture.  A mutation should make the suite say no for the
    # reason the mutation names.
    ('the last partial band never emitted',
     '    bands = (h + 5) / 6;',
     '    bands = h / 6;'),

    # The raster attributes tell the terminal the exact size.  Swapped, a
    # square frame still decodes and anything else does not.
    ('the raster attributes giving height before width',
     '    rv_buf_printf(out, "\\x1bP0;1;0q\\"1;1;%d;%d", w, h);',
     '    rv_buf_printf(out, "\\x1bP0;1;0q\\"1;1;%d;%d", h, w);'),

    # Sixel's colour registers are 0..100, not 0..255.  build_palette stores
    # them already converted; emitting the raw byte would be a picture that
    # is merely too bright, which is exactly the kind of wrong that looks
    # plausible in a photograph.
    ('the palette emitted in 0..255 rather than sixel\'s 0..100',
     '''        rv_buf_printf(out, "#%d;2;%d;%d;%d", i,
                      s->pal[i][0], s->pal[i][1], s->pal[i][2]);''',
     '''        rv_buf_printf(out, "#%d;2;%d;%d;%d", i,
                      s->pal[i][0] * 255 / 100, s->pal[i][1] * 255 / 100,
                      s->pal[i][2] * 255 / 100);'''),

    # A band's last row when h is not a multiple of six.  Writing all six
    # bits paints rows the image does not have.
    ('the final short band written as though it were full',
     '        int rows = (y0 + 6 < h ? y0 + 6 : h) - y0;',
     '        int rows = 6;'),

    # The gap between two columns a colour appears in.  Dropped, every entry
    # after a gap shifts left.
    ('the columns a colour skips not skipped',
     '''                if (gap > 0) {                 /* columns this colour skips */
                    p = put_run(p, run, cur);
                    run = 0;
                    p = put_run(p, gap, \'?\');
                }''',
     '''                if (gap > 0) {                 /* columns this colour skips */
                    p = put_run(p, run, cur);
                    run = 0;
                }'''),

    # The band separator.  Without it every band is drawn over the first.
    ('no band separator, so every band lands on the first',
     '        if (b + 1 < bands) rv_buf_puts(out, "-");',
     '        if (0 && b + 1 < bands) rv_buf_puts(out, "-");'),

    # The coarsest grid is what makes the palette search terminate.  6*6*6 is
    # 216 and fits; 7*7*7 is 343 and does not, so a frame with enough colours
    # would fall off the end of LEVELS.
    ('the coarsest grid too fine to be guaranteed to fit',
     '''static const int LEVELS[] = { 101, 64, 48, 32, 24, 16, 12, 8, 6 };''',
     '''static const int LEVELS[] = { 101, 64, 48, 32, 24, 16, 12, 8, 7 };'''),
]
