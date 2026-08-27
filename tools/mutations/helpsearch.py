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
SOURCE = 'src/app/help.c'
MUTATIONS = [
    # Counted once per topic instead of once per mention, so the list is
    # right and the order is the table's.  The test picks hillshade against
    # ternary for exactly this: the table lists ternary first, so the pair
    # only holds when the count did the ordering.
    ('every topic weighted the same, so the order is the table\'s',
     '        while (p && (p = find_ci(p, word)) != NULL) { hits[i]++; p++; }',
     ''),

    # The busiest topic found by scanning for the largest, so `>` is the
    # whole of the sort.  Reversed, the least useful topic leads.
    ('the least said about it first',
     '            if (hits[i] > 0 && (best < 0 || hits[i] > hits[best])) best = i;',
     '            if (hits[i] > 0 && (best < 0 || hits[i] < hits[best])) best = i;'),

    # A reader's word for the thing, dropped.
    ('the words a reader arrives with, forgotten',
     '        also = synonym_of(word);\n        if (also) matched = count_hits(t, n, also, hits);',
     ''),

    # Matched as a substring rather than whole, so "unmasked" would be
    # answered as though somebody had typed "mask".
    ('a reader\'s word matched inside a longer one',
     '        if (find_ci(word, SYNONYM[i].typed) &&\n            strlen(word) == strlen(SYNONYM[i].typed))',
     '        if (find_ci(word, SYNONYM[i].typed))'),

    # Said silently: the reader is shown topics about nodata having typed
    # dummy, and learns nothing about what to type next time.
    ('the substitution made without saying so',
     '''    if (also)
        sc_buf_printf(out, "  \\"%s\\" is not a word this manual uses -- "
                           "\\"%s\\" is, in %d topic%s\\n\\n",
                      word, also, matched, matched == 1 ? "" : "s");
    else''',
     '    if (0)\n        ;\n    else'),
]
