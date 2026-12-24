r"""util.c -- text out of a file, made safe to hand to a terminal.

A header whose cell type is `Sig`, ESC [ 2 J, ESC ] 0 ; owned, BEL, `ned` was
refused with a message that cleared the screen and retitled the window on
its way to saying so.  gty_text_scrub turns every control byte into `?`.

The mutations are in two directions on purpose.  Half let something through;
the other half eat something that is not a control, because a scrub that
also takes an accent out of a survey's name is a defect this project has
already had once, in a copy that cut a character in half.
"""
SOURCE = 'src/util/util.c'
MUTATIONS = [
    ('DEL let through',
     r"""        if ((p[i] < 0x20 && p[i] != '\n' && p[i] != '\t') || p[i] == 0x7f) {""",
     r"""        if ((p[i] < 0x20 && p[i] != '\n' && p[i] != '\t')) {"""),

    # ESC is 0x1b.  A bound one short of it scrubs every control anybody
    # could name except the one that matters.
    ('escape itself let through',
     r"""        if ((p[i] < 0x20 && p[i] != '\n' && p[i] != '\t') || p[i] == 0x7f) {""",
     r"""        if ((p[i] < 0x1b && p[i] != '\n' && p[i] != '\t') || p[i] == 0x7f) {"""),

    # Layout is not an attack, and --print info is made of both.
    ('a newline scrubbed with the rest',
     r"""        if ((p[i] < 0x20 && p[i] != '\n' && p[i] != '\t') || p[i] == 0x7f) {""",
     r"""        if ((p[i] < 0x20 && p[i] != '\t') || p[i] == 0x7f) {"""),

    # U+009B is CSI, and a terminal reading UTF-8 honors it.
    ('the C1 range let through',
     '                   p[i + 1] >= 0x80 && p[i + 1] <= 0x9f) {',
     '                   p[i + 1] >= 0x80 && p[i + 1] <= 0x8f) {'),

    # C2 A0 is a no-break space: one past the range, and a character.
    ('a no-break space taken for a control',
     '                   p[i + 1] >= 0x80 && p[i + 1] <= 0x9f) {',
     '                   p[i + 1] >= 0x80 && p[i + 1] <= 0xa0) {'),

    # A C2 that is the last byte it was told about has no second byte.
    ('the byte after the end looked at',
     '        } else if (p[i] == 0xc2 && i + 1 < n &&',
     '        } else if (p[i] == 0xc2 &&'),
]
