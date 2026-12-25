"""draw.c -- where metadata is shown, and a survey described as a survey."""
SOURCE = 'src/app/draw.c'
SUITE = 'meta'
MUTATIONS = [
    ('facts run together in the panel',
     'if (a->help_kind == GTY_HELP_INFO)\n        gty_buf_append',
     'if (0)\n        gty_buf_append'),
    ('a survey given its window\'s extent in :info',
     '        e = vec->extent;\n', ''),
    ('a unit after "nodata"',
     'ro.have_value ? ro.unit : "");', 'ro.unit);'),
    ('no unit on the color bar',
     'if (!a->diff && gty_raster_unit(a->raster, a->raster->band)) {',
     'if (0) {'),
    ('a feature that is not said on the status line',
     '    if (ro.said) {\n        char some[64];',
     '    if (0) {\n        char some[64];'),
]
