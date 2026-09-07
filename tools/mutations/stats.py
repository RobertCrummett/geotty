"""draw.c -- :stats, and whether every section of it is reached.

The report is now one function per heading and a list of six calls.  The
failure that arrangement makes possible is a heading dropped from the list:
silent at the compiler, and invisible unless something asserts that the
section is there.  A diagnostic nobody checks is a diagnostic that can go
quietly missing, which is worse than not having it -- the reader concludes
the thing it would have reported is not happening.
"""
SOURCE = 'src/app/draw.c'


def drop(name):
    return ('the %s section left out of the report' % name,
            '    stats_%s(a, out);\n' % name, '')


MUTATIONS = [
    drop('terminal'), drop('view'), drop('tiles'),
    drop('frames'), drop('datasets'),
    ('the log section left out of the report',
     '    stats_log(out);\n', ''),

    # Two of the four composites were missing from this report for as long
    # as it has existed.  Which one is on decides what every pixel means,
    # and a script was told about a difference and a swipe and left to
    # guess at a ternary or a stack.
    ('a ternary and a stack left out of the datasets section',
     '''    if (a->ternary) rv_buf_printf(out, "    ternary -- 1 red, 2 green, "
                                       "3 blue\\n");
    if (a->stack)   rv_buf_printf(out, "    stacked -- drawn bottom to "
                                       "top\\n");''',
     ''),

    # `layers hide` takes a dataset out of the picture and leaves it open,
    # so a list of names alone says it is being drawn when it is not.
    ('a hidden layer listed as though it were drawn',
     '''                      a->ds[i].shown ? "" : "  (hidden)");''',
     '''                      "");'''),
]
