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
]
