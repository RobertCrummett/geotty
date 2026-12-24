"""app.c -- / finds a word in a panel, n the next, N the one before.

Asked for from use: somebody looking for a word does not want to read the
topic.  The search is one pass over the panel's text that notes the first
match, the last, and the nearest either side of the cursor; each of those is
a place to be off by one, and the prompt it borrows from `:` is a place to
run the word as a command instead of looking for it.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    # n from on top of a match has to leave it.
    ('n finding the match the cursor is already on',
     '            if (next.line < 0 && (line > cur || (line == cur && k > col))) {',
     '            if (next.line < 0 && (line > cur || (line == cur && k >= col))) {'),

    # N is the nearest one behind, which is the last of those behind.
    ('N going to the first match behind the cursor, not the nearest',
     '            if (line < cur || (line == cur && k < col)) {',
     '            if (prev.line < 0 && (line < cur || (line == cur && k < col))) {'),

    ('a search that stops at the end instead of going round',
     '    if (wrapped) hit = dir > 0 ? first : last;',
     '    if (wrapped) return;'),

    ('going round to the wrong end',
     '    if (wrapped) hit = dir > 0 ? first : last;',
     '    if (wrapped) hit = dir > 0 ? last : first;'),

    # /ctrl-o finds Ctrl-O.
    ('lower case finding only lower case',
     "        if (pat[i] >= 'A' && pat[i] <= 'Z') fold = 0;",
     "        fold = 0;"),

    # /The is not /the: the count is of capitals only.
    ('a capital in the pattern not meaning capitals',
     "            if (fold && x >= 'A' && x <= 'Z') x = (unsigned char)(x + 32);",
     "            if (x >= 'A' && x <= 'Z') x = (unsigned char)(x + 32);"),

    ('a match that ends its line not found',
     '    for (k = from < 0 ? 0 : from; k + n <= len; k++) {',
     '    for (k = from < 0 ? 0 : from; k + n < len; k++) {'),

    ('the only match reported as one of several',
     '    if (hit.line == cur && hit.col == col) {',
     '    if (0) {'),

    # A panel that is not the manual does not send anybody to :h.
    ('every panel pointing at :h for a word it lacks',
     '''        if (a->help_kind == GTY_HELP_INDEX || a->help_kind == GTY_HELP_TOPIC ||
            a->help_kind == GTY_HELP_SEARCH)
            status(a, "%s is not in this text   (:h %s looks in every topic)",''',
     '''        if (1)
            status(a, "%s is not in this text   (:h %s looks in every topic)",'''),

    ('the manual not saying where else to look',
     '''        if (a->help_kind == GTY_HELP_INDEX || a->help_kind == GTY_HELP_TOPIC ||
            a->help_kind == GTY_HELP_SEARCH)
            status(a, "%s is not in this text   (:h %s looks in every topic)",''',
     '''        if (0)
            status(a, "%s is not in this text   (:h %s looks in every topic)",'''),

    # The prompt is the `:` editor; what is typed there must not be run.
    ('the word run as a command',
     "    case '/': enter_cmdline(a); a->cmd_mode = 2; a->count = 0; return;",
     "    case '/': enter_cmdline(a); a->count = 0; return;"),

    ('an empty line forgetting the last word instead of repeating it',
     '''                if (a->cmdlen > 0)
                    snprintf(a->help_pat, sizeof a->help_pat, "%s",''',
     '''                if (1)
                    snprintf(a->help_pat, sizeof a->help_pat, "%s",'''),

    # Half a pattern is a different pattern.
    ('a pattern too long to quote cut short and looked for',
     '            if (a->cmdlen >= (int)sizeof a->help_pat) {',
     '            if (0) {'),

    ('Up at the prompt not recalling the last word',
     '            if (ev->ch == GTY_K_UP && a->help_pat[0]) {',
     '            if (0) {'),

    ('n with nothing to look for doing nothing and saying nothing',
     '''    if (!pat[0]) {
        status(a, "nothing to look for yet -- / then a word, then Enter");
        return;
    }''',
     '''    if (!pat[0]) {
        return;
    }'''),
]
