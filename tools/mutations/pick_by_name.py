"""app.c -- one rule for picking a band, a dataset or a buffer by name.

Three commands pick one of several and all three have names to pick by.
:band was taught a name first; :ds answered one with "dataset must be
between 1 and 2", which is the fault it had been fixed of once already, and
:buffer answered "no buffer small   (:ls lists them)" -- a sentence about
names from a command that took none.

The rule is vim's :b rule: exact, then any unambiguous part.  A part rather
than a beginning, because these names are filenames and channel names and
what tells two apart is rarely at the front -- eagle_rad_equiv_u against
eagle_rad_equiv_th, raw_mag against comp_mag.  :band was written with a
prefix rule the day before and every example in its topic survives the
change; what the substring adds is `:band mag` naming the six channels of a
magnetic survey with mag in them, where a prefix found none.

Exact has to win outright or a name another contains could not be picked at
all: base against filtered_base.  Ambiguity is said rather than resolved.

And a number is never searched for.  Both fixtures in the test differ by a
"2" in the middle of one name, so `:ds 2` has to mean dataset two and not a
search -- which is why the name path is taken only when the argument does
not begin with a digit.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('the exact pass dropped, so base finds filtered_base',
     '        if (!*p && !*q) return i + 1;',
     '        if (!*q) return i + 1;'),

    ('a beginning rather than any part, so _a finds nothing',
     '        for (k = 0; k + wl <= nl; k++) {',
     '        for (k = 0; k < 1; k++) {'),

    ('ambiguity resolved to one of them rather than said',
     '    if (found > 1) { *ambig = found; return 0; }',
     '    if (found > 1) { *ambig = 0; return hit; }'),

    ('a dataset name refused with a range nobody typed',
     "            if (rest[0] < '0' || rest[0] > '9') {\n"
     '                int amb = 0, pick = pick_by_name(dataset_name_at, a, a->nds,\n'
     '                                                 rest, &amb);',
     '            if (0) {\n'
     '                int amb = 0, pick = pick_by_name(dataset_name_at, a, a->nds,\n'
     '                                                 rest, &amb);'),

    ('a buffer name refused by a command that speaks of names',
     "            if (rest[0] < '0' || rest[0] > '9') {\n"
     '                int amb = 0, pick = pick_by_name(buffer_name_at, a,\n'
     '                                                 GTY_MAX_BUFFERS, rest, &amb);',
     '            if (0) {\n'
     '                int amb = 0, pick = pick_by_name(buffer_name_at, a,\n'
     '                                                 GTY_MAX_BUFFERS, rest, &amb);'),

    ('a digit taken as a name, so :ds 2 searches for "2"',
     "            if (rest[0] < '0' || rest[0] > '9') {\n"
     '                int amb = 0, pick = pick_by_name(dataset_name_at, a, a->nds,\n'
     '                                                 rest, &amb);',
     '            if (1) {\n'
     '                int amb = 0, pick = pick_by_name(dataset_name_at, a, a->nds,\n'
     '                                                 rest, &amb);'),
]
