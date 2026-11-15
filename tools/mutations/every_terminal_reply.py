"""input.c -- reading Sixel out of a device-attributes reply.

Eight CSI parameters are kept and a DA1 reply runs to thirteen; everything
past the seventh separator overwrites the last slot.  Sixel is attribute 4,
and it used to be looked for among the eight that were kept, so it was seen
in the first seven places or the very last and nowhere between.  Every reply
captured so far lists it second, which is the only reason that had never
mattered.  It is noted as each parameter ends now.
"""
SOURCE = 'src/terminal/input.c'
MUTATIONS = [
    ('Sixel looked for among the parameters kept, not the ones sent',
     '        ev->ok = four;',
     '''        for (int k = 0; k < np; k++)
            if (params[k] == 4) ev->ok = 1;'''),

    # The last parameter has no separator after it: iTerm2's reply is
    # 62;4 and the 4 is the end of the sequence.
    ('the last parameter never looked at',
     '''            if (params[np] == 4) four = 1;
            final = c;''',
     '''            final = c;'''),

    # And one in the middle has no final byte after it: Windows Terminal's
    # is 61;4;6;... and the 4 ends at a semicolon.
    ('a parameter that ends at a separator never looked at',
     '''            if (params[np] == 4) four = 1;
            if (np < 7) np++;''',
     '''            if (np < 7) np++;'''),
]
