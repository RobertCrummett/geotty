"""raster.c -- the description beside a file."""
SOURCE = 'src/data/raster.c'
SUITE = 'meta'
MUTATIONS = [
    ('NAME.xml not looked for',
     'snprintf(x[2], sizeof x[2], "%s.xml", file);', ''),
    ('GDAL\'s companion not looked for',
     '{ ".xml", ".aux.xml" }', '{ ".xml", ".xml" }'),
]
