"""draw.c -- the status line, and which of its four lines wins.

status_text answers one of four things and the order it tries them in is the
whole of its behaviour: what is being typed, what was last said, what is
selected, and only then what is under the cursor.
"""
SOURCE = 'src/app/draw.c'
MUTATIONS = [
    ('the message hidden behind the line it answers',
     '''        if (a->status[0])
            snprintf(out, (size_t)outsz, ":%s  %s", a->cmdline, a->status);
        else
            snprintf(out, (size_t)outsz, ":%s", a->cmdline);''',
     '''        snprintf(out, (size_t)outsz, ":%s", a->cmdline);'''),

    ('a line reported as a region',
     '''        if (a->mode == SC_MODE_LINE) line_status(a, out, outsz, cols);
        else              region_status(a, out, outsz, cols);''',
     '''        region_status(a, out, outsz, cols);'''),
    ('a selection outranks the message that was just said',
     '''    if (a->status[0]) {
        snprintf(out, (size_t)outsz, "%s", a->status);
        return;
    }
    if (SC_SELECTING(a)) {''',
     '''    if (SC_SELECTING(a)) {
        if (a->mode == SC_MODE_LINE) line_status(a, out, outsz, cols);
        else              region_status(a, out, outsz, cols);
        return;
    }
    if (a->status[0]) {
        snprintf(out, (size_t)outsz, "%s", a->status);
        return;
    }
    if (0) {'''),
    ('a selection outranks the command being typed',
     '''    if (a->cmd_mode) {''',
     '''    if (a->cmd_mode && !SC_SELECTING(a)) {'''),
    ('the region loses its statistics rather than its ground extent',
     '''    field_add(&fs, 1, "-- REGION --");
    field_add(&fs, 2, "%s", dims);''',
     '''    field_add(&fs, 1, "-- REGION --");
    field_add(&fs, 5, "%s", dims);'''),
    ('the line measured from the cursor to itself',
     '''    double dx = a->cur_x - a->anchor_x;
    double dy = a->cur_y - a->anchor_y;''',
     '''    double dx = a->cur_x - a->cur_x;
    double dy = a->cur_y - a->cur_y;'''),
]
