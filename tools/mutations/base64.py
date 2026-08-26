"""base64.c -- what every graphics protocol wraps its pixels in."""
SOURCE = 'src/util/base64.c'
MUTATIONS = [
    ('the last group of two padded as though it were one',
     "*o++ = rem == 2 ? TAB[(v >> 6) & 63] : '=';",
     "*o++ = '=';"),
    ('the tail dropped entirely',
     'if (i < n) {',
     'if (0) {'),
    ('the encoded length rounded down instead of up',
     'return ((n + 2) / 3) * 4;',
     'return (n / 3) * 4;'),
    ('the second byte of a group left out',
     'uint32_t v = ((uint32_t)s[i] << 16) | ((uint32_t)s[i + 1] << 8) | s[i + 2];',
     'uint32_t v = ((uint32_t)s[i] << 16) | s[i + 2];'),
    ('the sextants taken in the wrong order',
     '''        *o++ = TAB[(v >> 18) & 63];
        *o++ = TAB[(v >> 12) & 63];
        *o++ = TAB[(v >> 6) & 63];
        *o++ = TAB[v & 63];''',
     '''        *o++ = TAB[v & 63];
        *o++ = TAB[(v >> 6) & 63];
        *o++ = TAB[(v >> 12) & 63];
        *o++ = TAB[(v >> 18) & 63];'''),
]
