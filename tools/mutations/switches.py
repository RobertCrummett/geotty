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

    # Expected to survive, and kept so a later run does not report it as a
    # gap for ever.  `!cd` reads as the condition that matters -- the verb
    # did not resolve -- but it cannot be the one doing the work: resolve
    # sets namb to 1 whenever it succeeds, so `namb == 0` is already false
    # for every verb that resolved.  The two terms cover the same case and
    # dropping either leaves the behaviour alone.  What actually holds the
    # rule is the `nor j` check in the switch-grammar test.
    ('the no prefix tried before the verb is given its own chance',
     '        if (!cd && namb == 0 && n > 2 && verb[0] == \'n\' && verb[1] == \'o\') {',
     '        if (namb == 0 && n > 2 && verb[0] == \'n\' && verb[1] == \'o\') {'),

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
