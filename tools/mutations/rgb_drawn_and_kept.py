"""session.c -- a session that was showing rgb comes back showing rgb.

The two composites share one field, and a session written from it has to
say which: `ternary on` replayed over three bands of a photograph is a
different picture, and nothing about it looks like an error.
"""
SOURCE = 'src/app/session.c'
MUTATIONS = [
    ('an rgb picture saved as a ternary one',
     '''        rv_buf_printf(out, a->ternary == RV_COMPOSE_RGB ? "rgb on\\n"
                                                        : "ternary on\\n");''',
     '''        rv_buf_printf(out, "ternary on\\n");'''),

    ('a ternary picture saved as an rgb one',
     '''        rv_buf_printf(out, a->ternary == RV_COMPOSE_RGB ? "rgb on\\n"
                                                        : "ternary on\\n");''',
     '''        rv_buf_printf(out, "rgb on\\n");'''),
]
