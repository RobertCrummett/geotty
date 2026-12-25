"""vector.c -- the first reading in the middle of its pixel, not its corner."""
SOURCE = 'src/data/vector.c'
SUITE = 'looking'
MUTATIONS = [
    ('the first reading on the corner',
     'v->extent.xmin - (w > 0.0 || h > 0.0 ? 0.5 : 50.5) * cell',
     'v->extent.xmin - (w > 0.0 || h > 0.0 ? 0.0 : 50.5) * cell'),
]
