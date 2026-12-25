r"""geotiff.c -- what a TIFF says in words.

Nothing here moves a sample, so a picture cannot show any of it wrong.  The
costly ones are a unit or a name on the wrong band.
"""
SOURCE = 'src/data/geotiff.c'
SUITE = 'tiff'
MUTATIONS = [
    ('one pass, so an item comes before the name it is filed under',
     'for (pass = 0; pass < 2; pass++) {',
     'for (pass = 1; pass < 2; pass++) {'),
    ('an item for a band the file does not have taken for one it does',
     'if (b < 0 || b >= im->lv[0].spp) in = 0;',
     'if (b < 0 || b >= im->lv[0].spp) b = 0;'),
    ('a value escaped twice decoded once',
     "if (strchr(v, '&') && !strchr(v, '<')) {",
     "if (strchr(v, '&') && strchr(v, '<')) {"),
    ('a unit given to the first band whoever it is for',
     'gty_meta_unit(m, b < 0 ? 0 : b, v);',
     'gty_meta_unit(m, 1, v);'),
    ('alpha put over the last color',
     'snprintf(im->name[inks + k], sizeof im->name[0], "alpha");',
     'snprintf(im->name[inks + k - 1], sizeof im->name[0], "alpha");'),
    ('no resolution given as one',
     '(N[i].tag == 282 || N[i].tag == 283) && s[0] == 1.0',
     '(N[i].tag == 282 || N[i].tag == 283) && s[0] == 0.0'),
    ('a citation read from past the end of the text',
     '                e[3] < len) {',
     '                e[3] < 4096 * 16) {'),
    ('a system spelled out in a citation not looked at',
     'if (!r->has_proj) crs_in_words(t, d, r);',
     ''),
    ('markup taken for a value',
     """== '<') gty_meta_xml(m, s, strlen(s));""",
     """== '>') gty_meta_xml(m, s, strlen(s));"""),
]
