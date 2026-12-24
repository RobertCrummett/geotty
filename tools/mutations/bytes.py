"""util.c -- a byte count in the unit somebody would say it in.

It writes the number in the one sentence a person gets when a file is
shorter than it says it is, and two readers show that sentence.  Every
mutation here is a boundary put in the wrong place, which is the way this
fails: the answer is still a number with a unit after it, still the right
order of magnitude, and quietly useless -- "the file has 0.0 MB" of a
twenty-kilobyte fragment, which is what native.c said before it shared this.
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

    # A name cut to fit its buffer, cut by bytes.  The failure is silent
    # and downstream: :info printed a lone lead byte, and nothing after
    # this can repair a string that no longer has characters in it.
    ('a name cut without regard for where a character ends',
     '        while (n > 0 && ((unsigned char)s[n] & 0xc0) == 0x80) n--;',
     ''),

    # And the guard that keeps a one-byte buffer from being written to.
    ('a buffer with room for nothing written to anyway',
     '    if (!out || outsz == 0) return;',
     '    if (!out) return;'),

    # The five readers that put a survey's name into a fixed field.  A
    # long name with an accent straddling the edge reached the status line
    # as a lead byte with nothing after it -- and unlike the column names,
    # this one has always been reachable: accented paths are a thing this
    # program went to trouble to support.
    ('a dataset name cut by bytes again',
     '    gty_utf8_copy(out, outsz, s, s ? strlen(s) : 0);',
     '    snprintf(out, outsz, "%s", s ? s : "");'),
]
