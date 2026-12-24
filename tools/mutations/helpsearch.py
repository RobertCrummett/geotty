"""help.c -- finding a topic by a word rather than by its name.

The manual is a set of topics with names, and knowing the name was the only
way in until this existed.  What is worth mutating here is not whether the
search runs -- a search that stopped working would take a panel with it and
several tests would say so -- but the two judgments inside it, both of
which fail quietly:

The ranking.  A word that a topic is about and a word it says once in
passing must not be offered as equals, and the only thing separating them
is the count.  Lose the ranking and the answer is still a list of the right
topics in the wrong order, which reads as correct.

The vocabulary.  "dummy" is what Geosoft calls a null sample and this
program reads Geosoft grids, so a reader arrives with that word.  Lose the
table and `:h dummy` says "no help", which is indistinguishable from the
manual genuinely not covering it.
"""
NL = chr(10)
SOURCE = 'src/app/help.c'
MUTATIONS = [
    # The keys, unsearchable again.  This is a keyboard-first program and
    # they were the one thing in it that could not be looked up: `:h V`
    # answered "in 25 topics", because V begins Value and View and Vector.
    ('the keys left out of the search',
     '    nkey = count_keys(word);',
     '    nkey = 0;'),

    # A key's case is its identity, which is true of nothing else here:
    # v draws a box and V draws a line.  Folded, both answer with both.
    ('a key matched with its case folded',
     "        if (strncmp(p, word, n) == 0 &&",
     "        if (find_ci(p, word) == p &&"),

    # And matched anywhere in the row rather than as a whole key, so a
    # single j would find every row with a j inside a word of it.
    ('a key matched inside another key',
     "            (p[n] == 0 || p[n] == ' ' || p[n] == '{' || p[n] == '/'))",
     "            (1))"),

    # Unanchored again, which is where this started: "om" in 27 topics,
    # ranked by how much ordinary English each one contains.
    ('a word matched anywhere rather than at the start of a word',
     """        if (p > hay) {
            int c = ascii_lower((unsigned char)p[-1]);
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) continue;
        }""",
     ''),

    # Anchored at both ends, which is the obvious over-correction: it
    # reads as stricter and it throws away every plural, so "percentile"
    # stops finding the sentence that says "percentiles".
    ('a word required to end where it ends',
     '        if (k == n) return p;',
     '        if (k == n && !(p[k] >= 97 && p[k] <= 122)) return p;'),

    # The near miss, which the shell and the panel both print and which
    # had drifted between them until it was composed in one place.  A
    # command name left out is `contrst` as a dead end; a hidden topic
    # left in is the agent reference advertised to anybody who mistypes a
    # five-letter word.
    ('a mistyped command left without its suggestion',
     '    for (i = 0; i < nc && k < cap; i++) names[k++] = c[i].name;',
     '    (void)c; (void)nc;'),

    ('a hidden topic offered as a suggestion',
     '        if (!t[i].hidden) names[k++] = t[i].name;',
     '        names[k++] = t[i].name;'),

    # The plural of a word the thesaurus translates.  "nulls" cut to
    # "null" is still not a word this manual uses, so the stem goes
    # through the table too or the fall-back stops one step short.
    ('the stem left out of the thesaurus',
     '                    const char *syn = synonym_of(cut);',
     '                    const char *syn = NULL;'),

    ('a plural left as a dead end',
     '                cut = stem_of(word, k, stem, sizeof stem);',
     '                cut = NULL;'),

    # And the gerunds, which arrived later and by the same argument: a
    # geophysicist types "stretching" and "contouring" before either
    # bare word, and both found nothing at all.
    ('the gerunds left out, so stretching finds nothing',
     '    for (k = 0; !also && k < GTY_NSTEMS; k++) {',
     '    for (k = 0; !also && k < 1; k++) {'),

    # The stem quoted back without being a word.  cmd_matches takes a
    # prefix, which search wants and this does not: "swip" is a prefix of
    # the swipe command, so the sentence read "swiping is not a word this
    # manual uses -- swip is".
    ('a stem quoted back that is only the start of a command',
     '                if (is_command_name(cut) || manual_uses_word(t, n, cut))',
     '                if (count_cmds(cut) || manual_uses_word(t, n, cut))'),

    # The same, through the prose rather than the command table: without
    # the far end closed, "hillshad" matches inside "hillshade".
    ('a stem quoted back that is only the start of a word',
     "            if (!(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') &&",
     "            if (1 || !(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') &&"),

    ('a gerund translated as well as cut',
     '                if (k == 0) {',
     '                if (k >= 0) {'),

    ('a three-letter name cut down until something matched',
     '    if (n < 4 || n + 1 >= sz) return NULL;',
     '    if (n < 2 || n + 1 >= sz) return NULL;'),

    # Counting only the topics, so an answer made entirely of commands
    # looks to every caller like no answer at all and is thrown away after
    # being composed.
    ('an answer of commands alone reported as no answer',
     '    return order + ncmd + nkey;',
     '    return order;'),

    # Matched as a substring rather than whole, so "unmasked" would be
    # answered as though somebody had typed "mask".
    ('a reader\'s word matched inside a longer one',
     '        if (find_ci(word, SYNONYM[i].typed) &&\n            strlen(word) == strlen(SYNONYM[i].typed))',
     '        if (find_ci(word, SYNONYM[i].typed))'),

    # Said silently: the reader is shown topics about nodata having typed
    # dummy, and learns nothing about what to type next time.
    ('the substitution made without saying so',
     '''    if (also && matched)
        gty_buf_printf(out, "  \\"%s\\" is not a word this manual uses -- "
                           "\\"%s\\" is, in %d topic%s\\n\\n",
                      word, also, matched, matched == 1 ? "" : "s");
    else if (also)''',
     '    if (0)\n        ;\n    else if (0)'),
]
