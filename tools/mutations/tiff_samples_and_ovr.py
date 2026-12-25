"""geotiff.c -- the .ovr beside a file, odd sample widths, and which decoder a
block goes to."""
SOURCE = 'src/data/geotiff.c'
SUITE = 'tiff'
MUTATIONS = [
    ('an .ovr opened by name found to be its own pyramid',
     'if (strcmp(side[n], path) != 0) n++;', 'n++;'),
    ('the .ovr not watched for',
     'gty_raster_beside(r, side[i]);', ';'),
    ('an .ovr used over the overviews inside',
     'add_levels(im, t, 1);', ';'),
    ('an .ovr of another raster not mentioned',
     't ? "does not fit" : "not a TIFF"', '"not a TIFF"'),
    ('an older .ovr not mentioned', '? ", older" : ""', '? "" : ""'),
    ('a row of odd bits not padded to a byte',
     '(uint64_t)l->bits + 7) / 8;', '(uint64_t)l->bits) / 8;'),
    ('bits taken from the low end of a byte',
     '(v >> (have - need))', '(v >> (bit & 7))'),
    ('a sixteen-bit subnormal given the hidden bit',
     'e == 0  ? ldexp(f, -24)', 'e == 0  ? ldexp(1024 + f, -25)'),
    ('a block never written read from the header',
     'if (l->off[idx] == 0) return 0;', ''),
    ('what LERC was compressed with again ignored',
     'l->lerc_add = (int)par[1];', 'l->lerc_add = 0;'),
    ('a predictor undone on LERC, which has none',
     'l->predictor = 1;\n    }', '}'),
    ('twenty-four bits read the same in a big-endian file',
     'if (l->bits == 24 && l->swap) {', 'if (0) {'),
]
