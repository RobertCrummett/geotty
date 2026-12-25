"""app.c -- the range of a channel that is one value throughout."""
SOURCE = 'src/app/app.c'
SUITE = 'looking'
MUTATIONS = [
    ('a constant channel shown as 0 to 1',
     '(a->raster->has_range && gty_raster_vector(a->raster) && lo == hi) ||',
     '0 ||'),
]
