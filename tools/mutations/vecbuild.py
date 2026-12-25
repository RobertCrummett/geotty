SOURCE = 'src/data/vecbuild.c'
MUTATIONS = [
    ('a missing value written as nought',
     'for (i = b->have[f]; i < from; i++) b->col[f][i] = (float)NAN;',
     'for (i = b->have[f]; i < from; i++) b->col[f][i] = 0.0f;'),
    ('the record number shown first',
     'if (!even || steps < 2) return f;',
     'return f;'),
    ('a number past what a double holds divided anyway',
     'if (digits <= 19 && all <= (1ULL << 53) && places <= 22 &&',
     'if (digits <= 19 && places <= 22 &&'),
    ('flat heights offered as a channel',
     'use_z = isfinite(b->z[i]) && b->z[i] != 0.0f;',
     'use_z = isfinite(b->z[i]);'),
    ('an infinite position counted as a place',
     'if (fabs(x) <= VB_FAR && fabs(y) <= VB_FAR) b->placed++;',
     'if (fabs(x) <= HUGE_VAL) b->placed++;'),
]
