"""raster.c -- a dataset is every file it was read from."""
SOURCE = 'src/data/raster.c'
MUTATIONS = [
    ('only the file that was named watched',
     '    for (i = 0; i < r->nbeside; i++) {',
     '    for (i = 0; i < 0; i++) {'),
]
