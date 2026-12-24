"""render.c -- the primaries, where the ternary basis would tint a photograph.

The three ramps of a ternary image are balanced so that no channel appears
to dominate, which is right for three unrelated counts and wrong for three
bands of light: a pixel the file says is 255, 100, 40 has to come out as
that.
"""
SOURCE = 'src/render/render.c'
MUTATIONS = [
    ('three bands of light drawn through the ternary basis',
     '            if (o->primaries) { sum[c] += k * 255 / (GTY_CMAP_SIZE - 1); continue; }',
     '            if (0) { sum[c] += k * 255 / (GTY_CMAP_SIZE - 1); continue; }'),

    ('every band added to the red channel',
     '            if (o->primaries) { sum[c] += k * 255 / (GTY_CMAP_SIZE - 1); continue; }',
     '            if (o->primaries) { sum[0] += k * 255 / (GTY_CMAP_SIZE - 1); continue; }'),
]
