"""gfx.c -- the factory every backend is reached through.

Fifty-seven lines, no mutations, and three separate things depend on it being
exactly right: the name lookup that turns `--gfx sixel` into a backend, the
order of the list, which is what `rv --help` and every refusal print, and the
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
     '    if (!name || !*name) return rv_gfx_quadrant_create();',
     '    if (!name || !*name) return rv_gfx_sixel_create();'),

    # An unknown name has to be refused.  Falling back to a default instead
    # means `--gfx kitty` silently draws something rather than exiting 2,
    # which is the behaviour the manual and exitcheck both name.
    ('an unknown backend name quietly given the default',
     '    return NULL;\n}',
     '    return rv_gfx_quadrant_create();\n}'),

    # The image bracket.  Both pixel backends call these; without them the
    # terminal discards the image and the frame is blank, with every byte of
    # the payload still correct.
    ('the cursor left hidden, which is a frame a terminal discards',
     'void rv_gfx_show_cursor(rv_buf *out) { rv_buf_puts(out, "\\x1b[?25h"); }',
     'void rv_gfx_show_cursor(rv_buf *out) { (void)out; }'),

    # The order the list is printed in.  It is ranked deliberately -- pixel
    # protocols first, then the text grids by detail -- and everything that
    # prints the backends gets that order from here.
    ('the backend list no longer ranked, pixel protocols last',
     '''    { "sixel",    rv_gfx_sixel_create    },
    { "iterm",    rv_gfx_iterm_create    },
    { "sextant",  rv_gfx_sextant_create  },
    { "quadrant", rv_gfx_quadrant_create },
    { "ansi",     rv_gfx_ansi_create     },''',
     '''    { "ansi",     rv_gfx_ansi_create     },
    { "quadrant", rv_gfx_quadrant_create },
    { "sextant",  rv_gfx_sextant_create  },
    { "iterm",    rv_gfx_iterm_create    },
    { "sixel",    rv_gfx_sixel_create    },'''),
]
