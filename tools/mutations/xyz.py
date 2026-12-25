"""xyz.c -- which columns of a text file are the coordinates.

The whole reader turns on a guess, and a guess that is quietly wrong draws a
survey in the wrong shape rather than refusing.  Every rule the guess uses is
removed here in turn.
"""
SOURCE = 'src/data/xyz.c'
SUITE = 'vector'
MUTATIONS = [
    # The refusal describing the search for a table rather than the file.
    # The pass that finds the shape starts at two columns on purpose, so
    # when it finds nothing both counters are still zero -- and reporting
    # them as they stood called ak_10km.ast of the Alaska compilation,
    # half a million readings one to a line, "0 columns of 0 rows".
    ('a file with readings in it reported as empty',
     '        for (i = 1; i <= XYZ_MAXCOL; i++)',
     '        for (i = 1; i < 1; i++)'),

    # And the other way: a constant that reads well on one file and is
    # wrong about every other, including one that really is empty.
    ('every refused file called one column',
     '            if (counts[i] > deep) { deep = counts[i]; wide = i; }',
     '            { deep = 1; wide = 1; }'),

    # The doubt, unsaid.  When both coordinate columns fit inside ninety
    # degrees and no name says which is which, the file's order stands and
    # that is a guess -- africa.ast is fourteen thousand South African
    # gravity stations drawn in the Atlantic off Morocco, looking exactly
    # as confident as the sibling with a header that is right.
    ('a guessed order reported as a reading',
     '            else guessed = 1;',
     '            else guessed = 0;'),

    # And said always, which is the other way to say nothing: a note on
    # every file is a note about no file.
    ('every order called a guess',
     '        int swap = 0, guessed = 0, faint;',
     '        int swap = 0, guessed = 1, faint;'),

    # The rule itself.  Without occupancy the first admissible pair wins,
    # which for a survey with the channels written first is two channels.
    ('the pair chosen without looking at what it fills',
     'occ = occupancy(&col[i], &col[j], nrow);',
     'occ = 1.0;'),
    ('occupancy counted over the wrong axis',
     'cell = iw * OCC_N + iu;',
     'cell = iu;'),

    # The tie-break.  An easting and a line number fill the grid equally
    # against a northing, so without this the line number can win -- and a
    # survey drawn against line numbers is twenty times too narrow.
    ('no squareness tie-break between two pairs that fill equally',
     'occ -= 0.05 * fabs(log10(span / (col[j].max - col[j].min)));',
     ';'),

    # A fiducial or record number climbs by a fixed step and correlates
    # perfectly with position along a line.  It is not a position.
    # Expected to survive today, and kept because that may not last.  The
    # occupancy rule already beats every counter in every fixture here: a
    # column climbing by one per reading makes a staircase against any
    # coordinate, and a staircase fills a thirty-second of the grid.  So this
    # guard is belt and braces, and no test makes it bite.  It stays because
    # the case it is for is real -- a time channel on a raster-scanned survey
    # can fill the grid -- and because it costs one comparison.
    ('a counter allowed to be a coordinate',
     '    if (c->counter) return 0;',
     '''''',
     'occupancy already beats every counter in the fixtures; this is the '
     'second line of defense and no fixture reaches it'),
    ('a counter never recognized as one',
     'col[i].counter = started && uniform && first_step != 0.0;',
     'col[i].counter = 0;'),

    # Which of the pair is x.  Getting this the wrong way round transposes
    # the survey, which looks plausible and is not.
    ('latitude and longitude the wrong way round',
     '        if (swap) { int s = bx; bx = by; by = s; }',
     '        (void)swap;'),

    # The grouping into flight lines.
    ('no line column, so a survey is a cloud of dots',
     'cl = pick_line_column(col, ncol, nrow, cx, cy);',
     'cl = -1;'),
    ('the line column taken to change on every row',
     'if (col[i].changes < 1 || col[i].changes > nrow / 16) continue;',
     'if (col[i].changes < 1) continue;'),

    # Reading the file at all.
    ('the header row taken as data',
     'if (named || numeric * 2 < ncol)',
     'if (named)'),
    ('the delimiter never detected, so every line is one field',
     'delim = pick_delim(text, end);',
     'delim = 0;'),
    ('comments read as rows of numbers',
     '        if (is_comment(p)) {\n            const char *q = p;',
     '        if (0) {\n            const char *q = p;'),

    # Expected to survive, and worth saying why so a later run does not
    # report it as a gap for ever.  The digit ratio decides which *message* a
    # page of prose gets, not whether it opens: gty_xyz_open goes on to look
    # for a table of numbers and refuses when there is none.  What the ratio
    # really guards is the dispatcher -- it is the last thing tried, and a
    # looser test would have it claim files another reader should see.  No
    # check can distinguish two refusals of the same file.
    ('prose accepted as a table',
     'return printable > 0 && digits * 5 > seen;',
     'return printable > 0;',
     'the reader refuses prose either way; only the wording changes'),

    # And the same three bytes glued to the first column's name.
    ('the mark left on the front of the first column name',
     '''        memmove(text, text + 3, (size_t)(size - 3) + 1);
        size -= 3;''',
     ''),

    # A column called Elevation with an accent in it is text.  Waving every
    # high byte through would pass this too -- and would weaken the test
    # against binary, which is why the sequence is checked instead.
    ('any high byte accepted, well-formed or not',
     '''            len = utf8_len(m + i, n - i);
            if (len == 0) return 0;''',
     '            len = 1;'),

    # Occupancy alone is a statement about units and needs no names, which
    # is what makes it work on a file that has none.  It is not enough when
    # the file does have them: on a real spectrometer log flown east-west,
    # `Lon` against `radon` filled the grid better than `Lon` against
    # `Lat`, because latitude takes one value per line and a gas count is
    # continuous.  The file opened twenty degrees tall, in EPSG:4326.
    ('a column that says what it is beaten by one that fills better',
     '    if (nx >= 0) { bx = nx; by = ny; }',
     ''),

    # What the format says besides positions and numbers.
    ('a letter no name for an axis',
     'if (k == n) { *faint = W[i].faint; return W[i].axis; }',
     'if (k == n && !W[i].faint) return W[i].axis;'),
    ('a component called X taken before a longitude',
     'named = !a || !b || a == b ? 0 : f1 || f2 ? 1 : 2;',
     'named = !a || !b || a == b ? 0 : 1;'),
    ('a title deciding what separates the fields',
     'if (agree * 4 >= nl * 3) return CAND[i];',
     ''),
    ('a comma in quotes separating',
     '            p = past_quotes(p, end, delim);\n',
     ''),
    ('a column of words kept as an empty channel',
     'is_text[i] = col[i].finite == 0 && col[i].words > 0;',
     'is_text[i] = 0;'),
    ('what one reading of a line says given to the line',
     'if (!same) continue;',
     ''),
    ('any sentence above the table its header',
     'return east && north;',
     'return 1;'),
    ('a row of units read as a title',
     'return any;',
     'return 0;'),
    ('a row of dashes kept as a remark',
     'strspn(q, "-=_*~+ \\r") < (size_t)(e - q)',
     '1'),
    ('an even traverse refused although it is named',
     '(axis_exactly(c->name, &faint) && c->finite * 10 >= nrow * 9)',
     '(axis_exactly(c->name, &faint) && 0)'),
]
