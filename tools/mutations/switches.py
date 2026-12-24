"""app.c -- vim's three forms for a switch, and the ways they go quiet.

Bare turns it on, `on` and `off` say which, `no` in front turns it off,
and a
`?` on the end asks.  The failures worth catching are the ones that still
look like a working command line: a question that sets, a `no` that reads
a command it should have left alone, a switch that answers with the value
it was about to take rather than the one it has.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    # :syntax back to the raster half of the percentile lookup, which is
    # where it was.  A magnetic survey delivered as flight lines then took
    # the diverging colormap over whatever range it had -- [1.264, 7.262]
    # with coolwarm over it on the geodawn spectrometer, zero nowhere near
    # the middle, under the words "a signed residual field".
    ('the percentiles read only from the raster half',
     '    if (gty_raster_vector(a->raster))',
     '    if (0)'),

    # And counts left spanning their outliers.  The geodawn spectrometer's
    # corrected potassium runs 1.264 to 7.262 over the file and 1.677 to
    # 4.16 on screen, so opened whole the part being looked at gets a
    # fifth of the ramp.
    ('counts not stretched to what is on screen',
     '    { "radiometric", "counts: potassium, thorium, uranium", 0, 1, "viridis"  },',
     '    { "radiometric", "counts: potassium, thorium, uranium", 0, 0, "viridis"  },'),

    ('a question that sets rather than asks',
     '''    if (a->cmd_query) {
        a->cmd_query_seen = 1;
        a->cmd_query_value = now;
        return now;                        /* asked, so nothing changes */
    }''',
     ''),

    ('the question answered with the value it was about to take',
     '        a->cmd_query_value = now;',
     '        a->cmd_query_value = !now;'),

    # Expected to survive, and said so in the fourth field rather than only
    # in this comment -- which is what the comment always meant by "kept so
    # a later run does not report it as a gap for ever".  Written as a
    # three-tuple it was reported as a gap on every run, and a summary that
    # always says "1 mutation nothing noticed" is a summary nobody reads.
    ('the no prefix tried before the verb is given its own chance',
     '        if (!cd && namb == 0 && n > 2 && verb[0] == \'n\' && verb[1] == \'o\') {',
     '        if (namb == 0 && n > 2 && verb[0] == \'n\' && verb[1] == \'o\') {',
     'the two terms cover the same case: resolve sets namb to 1 whenever it succeeds, so namb == 0 is already false for every verb that resolved.  The `nor j` check in the switch-grammar test is what holds the rule'),

    ('the no prefix taken for any command, switch or not',
     "            if (nd && nd->args && strstr(nd->args, \"on|off\")) {",
     '            if (nd) {'),

    ('a question with an argument taken as an instruction',
     '''        if (*rest) {
            status(a, "%s? asks; drop the %s to set it", verb, rest);
            return -1;
        }''',
     ''),

    ('the suffix lost when Tab completes the name',
     '''                if (suffix) {
                    len = strlen(a->cmdline);
                    if (len + 2 <= sizeof a->cmdline) {
                        a->cmdline[len] = suffix;
                        a->cmdline[len + 1] = 0;
                    }
                }''',
     '                (void)suffix;'),
]
