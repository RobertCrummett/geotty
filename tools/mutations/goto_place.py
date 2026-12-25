"""draw.c -- a place asked for by name, and the unit of the ground."""
SOURCE = 'src/app/draw.c'
SUITE = 'looking'
MUTATIONS = [
    ('the pixel past the middle answering for the middle',
     '    if (!a->probe_from_mouse) {\n        const double lscale',
     '    if (0) {\n        const double lscale'),
    ('a survey\'s extent taken from its window',
     'gty_extent e = vec ? vec->extent', 'gty_extent e = 0 ? vec->extent'),
    ('meters said of a file that might be in degrees',
     '           e.ymin >= -91.0 && e.ymax <= 91.0 ? -1 : 1;',
     '           e.ymin >= -91.0 && e.ymax <= 91.0 ? 1 : 1;'),
    ('the edge\'s value given for a place off the data',
     'return wait && a->missed &&', 'return 0 && a->missed &&'),
]
