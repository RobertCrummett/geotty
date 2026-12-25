"""vecdraw.c -- which way a survey line's trace leans, and how far."""
SOURCE = 'src/render/vecdraw.c'
SUITE = 'looking'
MUTATIONS = [
    ('a trace to the left of travel, so alternate lines turn over',
     'if (nx * 0.92 - ny * 0.38 < 0.0) { nx = -nx; ny = -ny; }', ''),
    ('a rule that changes its mind at north, where lines are flown',
     'if (nx * 0.92 - ny * 0.38 < 0.0) { nx = -nx; ny = -ny; }',
     'if (ny > 0.0) { nx = -nx; ny = -ny; }'),
    ('a high value leaning down',
     'if (nx * 0.92 - ny * 0.38 < 0.0) {', 'if (nx * 0.92 - ny * 0.38 > 0.0) {'),
    ('a tall pixel taken for a square one',
     '    tall = o->wiggle * par;', '    tall = o->wiggle;'),
    ('the bottom of the range on the track',
     't->mid = (o->vmin + o->vmax) * 0.5;', 't->mid = o->vmin;'),
    ('no track under the trace',
     '                if (have_track)\n', '                if (0)\n'),
    ('traces drawn when nobody asked',
     'if (!(o->wiggle > 0.0) || !(span > 0.0) || !vec->lines) return 0;',
     'if (!(span > 0.0) || !vec->lines) return 0;'),
]
