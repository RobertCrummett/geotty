"""util/png.c -- the encoder that writes files the user keeps.

--render and :w produce a PNG; the iTerm2 backend produces one sixty times a
second.  A defect here is not a wrong pixel on screen, it is a file on disk
that another program will refuse or, worse, read differently.

The stored-deflate framing is now one function serving both the truecolour
and the paletted encoder, so these mutations exercise both at once.  The
adler32 is the part the comment calls easy to get wrong: it covers the
uncompressed data -- the rows and their filter bytes -- and not the block
headers interleaved with them.
"""
SOURCE = 'src/util/png.c'
MUTATIONS = [
    ('every stored block marked final, not only the last',
     'idat[ip++] = (uint8_t)(take == left ? 1 : 0);   /* BFINAL, stored */',
     'idat[ip++] = 1;'),
    ('the stored block length complement not complemented',
     '''        idat[ip++] = (uint8_t)(~take & 0xff);
        idat[ip++] = (uint8_t)((~take >> 8) & 0xff);''',
     '''        idat[ip++] = (uint8_t)(take & 0xff);
        idat[ip++] = (uint8_t)((take >> 8) & 0xff);'''),
    ('the filter byte left out of the adler32',
     '''                idat[ip++] = FILTER_NONE;
                adler_update(&a, &b, &FILTER_NONE, 1);''',
     '''                idat[ip++] = FILTER_NONE;'''),
    ('the adler32 halves the wrong way round',
     '''    idat[ip++] = (uint8_t)(b >> 8);
    idat[ip++] = (uint8_t)b;
    idat[ip++] = (uint8_t)(a >> 8);
    idat[ip++] = (uint8_t)a;''',
     '''    idat[ip++] = (uint8_t)(a >> 8);
    idat[ip++] = (uint8_t)a;
    idat[ip++] = (uint8_t)(b >> 8);
    idat[ip++] = (uint8_t)b;'''),
    ('a row written past its end into the next one',
     'chunk = row - col;',
     'chunk = row;'),
    ('the palette written with the truecolour colour type',
     '    png_open(out, w, h, 3);',
     '    png_open(out, w, h, 2);'),
    ('the CRC not finished with the final complement',
     'put_be32(b, c ^ 0xffffffffu);',
     'put_be32(b, c);'),
    ('the slice-by-eight CRC tables indexed in the other order',
     '''        c = crc_table[7][ a        & 0xff] ^
            crc_table[6][(a >>  8) & 0xff] ^''',
     '''        c = crc_table[6][ a        & 0xff] ^
            crc_table[7][(a >>  8) & 0xff] ^'''),
    ('the adler modulo dropped, so the sums are allowed to wrap',
     '''        a %= 65521;
        b %= 65521;''',
     '        (void)0;'),
]
