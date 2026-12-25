SOURCE = 'src/data/wkt.c'
SUITE = 'geojson'
MUTATIONS = [
    ('a measure taken for a height',
     'if (n < 3 || m) v[2] = NAN;',
     'if (n < 3) v[2] = NAN;'),
    ('a doubled quote ends the field',
     "while (q < end && (*q != '\"' || (q + 1 < end && q[1] == '\"')))",
     "while (q < end && *q != '\"')"),
    ('the commas of an unquoted geometry split it',
     '        if (g) q = g;\n',
     '        if (0) q = g;\n'),
    ('two systems drawn as one',
     'else if (id && id != r.srid) r.other_srid = id;',
     ''),
    ('the control points of an arc joined up',
     'if (kind == CURVED) {',
     'if (0) {'),
    ('a number cut short by the end of the file believed',
     'if (n < 2 || blank(p, end) >= end) return NULL;',
     'if (n < 2) return NULL;'),

    # What the format says besides positions and numbers.
    ('doubled quotes left double',
     'if (quoted && s[i] == \'"\') i++;',
     ''),
    ('remarks above the table skipped',
     '    remarks(&r.b, text, p);\n',
     ''),
    ('a code said only as the number it makes',
     "(n > 1 && s[0] == '0' && s[1] >= '0' && s[1] <= '9'))",
     '0)'),
]
