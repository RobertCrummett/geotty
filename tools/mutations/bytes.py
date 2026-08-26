"""util.c -- a byte count in the unit somebody would say it in.

It writes the number in the one sentence a person gets when a file is
shorter than it says it is, and two readers show that sentence.  Every
mutation here is a boundary put in the wrong place, which is the way this
fails: the answer is still a number with a unit after it, still the right
order of magnitude, and quietly useless -- "the file has 0.0 MB" of a
twenty-kilobyte fragment, which is what rvr.c said before it shared this.
"""
SOURCE = 'src/util/util.c'
MUTATIONS = [
    # A kilobyte is 1024 bytes and the boundary belongs at it, not past
    # it.  One byte out and 1024 reads as "1024 bytes".
    ('the kilobyte boundary one byte too high',
     '    else if (n >= 1024.0)\n'
     '        snprintf(out, outsz, "%.1f kB", n / 1024.0);',
     '    else if (n > 1024.0)\n'
     '        snprintf(out, outsz, "%.1f kB", n / 1024.0);'),

    # Everything in megabytes, which is the fault this helper was moved
    # to util/ to stop one reader repeating.
    ('every size in megabytes, however small',
     '    if (n >= 1024.0 * 1024.0 * 1024.0)',
     '    if (0)'),

    # Divided by the wrong unit: the number is wrong by a thousand and
    # the unit still says kB, so nothing about the shape of the answer
    # looks amiss.
    ('kilobytes divided as though they were megabytes',
     '        snprintf(out, outsz, "%.1f kB", n / 1024.0);',
     '        snprintf(out, outsz, "%.1f kB", n / (1024.0 * 1024.0));'),
]
