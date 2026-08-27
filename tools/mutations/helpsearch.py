"""help.c -- finding a topic by a word rather than by its name.

The manual is a set of topics with names, and knowing the name was the only
way in until this existed.  What is worth mutating here is not whether the
search runs -- a search that stopped working would take a panel with it and
several tests would say so -- but the two judgements inside it, both of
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
    # Counted once per topic instead of once per mention, so the list is
    # right and the order is the table's.  The test picks hillshade against
    # ternary for exactly this: the table lists ternary first, so the pair
    # only holds when the count did the ordering.
    ('every topic weighted the same, so the order is the table\'s',
     '        while (p && (p = scan_ci(body, p, word)) != NULL) { hits[i]++; p++; }',
     ''),

    # The busiest topic found by scanning for the largest, so `>` is the
    # whole of the sort.  Reversed, the least useful topic leads.
    ('the least said about it first',
     '            if (hits[i] > 0 && (best < 0 || hits[i] > hits[best])) best = i;',
     '            if (hits[i] > 0 && (best < 0 || hits[i] < hits[best])) best = i;'),

    # A reader's word for the thing, dropped.
    ('the words a reader arrives with, forgotten',
     '        also = synonym_of(word);',
     '        also = NULL;'),

    # A command is manual too.  Of seventy-three command names, `quit` and
    # `bdelete` appear in no topic's prose, so without this `:h quit` said
    # nothing whatever about the command for leaving -- and a reader asking
    # "how do I stretch to percentiles" got the topics that mention the
    # word rather than :auto, whose whole summary is that sentence.
    ('the commands left out of the search',
     '    ncmd = count_cmds(word);',
     '    ncmd = 0;'),

    # The plural, left where it was: a typed word longer than the manual's
    # word can never match it as a substring, so "radiometrics" was a dead
    # end in a viewer written for radiometric data.  Both halves mutate --
    # the fall-back itself, and the four-letter floor that keeps a short
    # name from being cut to two letters that match half the manual.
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
     '            const char *syn = cut ? synonym_of(cut) : NULL;',
     '            const char *syn = NULL;'),

    ('a plural left as a dead end',
     '            const char *cut = stem_of(word, stem, sizeof stem);',
     '            const char *cut = NULL;'),

    ('a three-letter name cut down until something matched',
     '    if (n < 4 || n >= sz ||',
     '    if (n < 2 || n >= sz ||'),

    # Counting only the topics, so an answer made entirely of commands
    # looks to every caller like no answer at all and is thrown away after
    # being composed.
    ('an answer of commands alone reported as no answer',
     '    return order + ncmd;',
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
        sc_buf_printf(out, "  \\"%s\\" is not a word this manual uses -- "
                           "\\"%s\\" is, in %d topic%s\\n\\n",
                      word, also, matched, matched == 1 ? "" : "s");
    else if (also)''',
     '    if (0)\n        ;\n    else if (0)'),
]
