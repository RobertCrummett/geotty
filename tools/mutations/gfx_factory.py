"""gfx.c -- the factory every backend is reached through.

Fifty-seven lines, no mutations, and three separate things depend on it being
exactly right: the name lookup that turns `--gfx sixel` into a backend, the
order of the list, which is what `geotty --help` and every refusal print, and the
default when nobody has said -- which used to be Kitty, a backend that drew
nothing on any supported terminal, so the first frame of every session was
blank.

The cursor pair is here too, and is the least obvious thing in the file: an
image emitted with the cursor hidden is silently discarded, which was
established by measurement and is why both pixel backends bracket their
output with these.  A mutation that drops the bracketing produces a program
that is correct in every byte a test can compare and draws nothing on a real
terminal, so what catches it is a test asserting the bracket rather than the
picture -- which is the honest limit and is written into the group.
"""
SOURCE = 'src/terminal/gfx.c'
MUTATIONS = [
    # The default with no name.  Kitty was the old answer and drew nothing;
    # a pixel backend is the same gamble by another route, since the terminal
    # has not been probed when this runs.
    ('the default a pixel backend again, before the terminal is probed',
     '    if (!name || !*name) return gty_gfx_quadrant_create();',
     '    if (!name || !*name) return gty_gfx_sixel_create();'),

    # An unknown name has to be refused.  Falling back to a default instead
    # means `--gfx kitty` silently draws something rather than exiting 2,
    # which is the behavior the manual and exitcheck both name.
    ('an unknown backend name quietly given the default',
     '    return NULL;\n}',
     '    return gty_gfx_quadrant_create();\n}'),

    # The image bracket.  Both pixel backends call these; without them the
    # terminal discards the image and the frame is blank, with every byte of
    # the payload still correct.
    ('the cursor left hidden, which is a frame a terminal discards',
     'void gty_gfx_show_cursor(gty_buf *out) { gty_buf_puts(out, "\\x1b[?25h"); }',
     'void gty_gfx_show_cursor(gty_buf *out) { (void)out; }'),

    # The order the list is printed in.  It is ranked deliberately -- pixel
    # protocols first, then the text grids by detail -- and everything that
    # prints the backends gets that order from here.
    ('the backend list no longer ranked, pixel protocols last',
     '''    { "sixel",    gty_gfx_sixel_create    },
    { "iterm",    gty_gfx_iterm_create    },
    { "sextant",  gty_gfx_sextant_create  },
    { "quadrant", gty_gfx_quadrant_create },
    { "ansi",     gty_gfx_ansi_create     },''',
     '''    { "ansi",     gty_gfx_ansi_create     },
    { "quadrant", gty_gfx_quadrant_create },
    { "sextant",  gty_gfx_sextant_create  },
    { "iterm",    gty_gfx_iterm_create    },
    { "sixel",    gty_gfx_sixel_create    },'''),
]
