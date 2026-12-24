"""draw.c -- the status line, and which of its four lines wins.

status_text answers one of four things and the order it tries them in is the
whole of its behavior: what is being typed, what was last said, what is
selected, and only then what is under the cursor.
"""
SOURCE = 'src/app/draw.c'
MUTATIONS = [
    ('the caret left wherever the frame ended',
     '''        gty_term_move(out, a->term.rows, col);
        gty_term_cursor(out, 1);''',
     '        gty_term_cursor(out, 1);'),

    ('the caret measured in bytes, so an accent moves it',
     'int col = 2 + gty_term_columns(a->cmdline);',
     'int col = 2 + (int)strlen(a->cmdline);'),

    ('the message hidden behind the line it answers',
     '''        if (a->status[0])
            snprintf(out, (size_t)outsz, "%c%s  %s", lead, a->cmdline,
                     a->status);
        else
            snprintf(out, (size_t)outsz, "%c%s", lead, a->cmdline);''',
     '''        snprintf(out, (size_t)outsz, "%c%s", lead, a->cmdline);'''),

    ('a line reported as a region',
     '''        if (a->mode == GTY_MODE_LINE) line_status(a, out, outsz, cols);
        else              region_status(a, out, outsz, cols);''',
     '''        region_status(a, out, outsz, cols);'''),
    ('a selection outranks the message that was just said',
     '''    if (a->status[0]) {
        snprintf(out, (size_t)outsz, "%s", a->status);
        return;
    }
    if (GTY_SELECTING(a)) {''',
     '''    if (GTY_SELECTING(a)) {
        if (a->mode == GTY_MODE_LINE) line_status(a, out, outsz, cols);
        else              region_status(a, out, outsz, cols);
        return;
    }
    if (a->status[0]) {
        snprintf(out, (size_t)outsz, "%s", a->status);
        return;
    }
    if (0) {'''),
    # Quoted with the comment under it: draw_status grew an "if
    # (a->cmd_mode)" of its own when the caret arrived, and a mutation has
    # to name exactly one place.
    ('a selection outranks the command being typed',
     '''    if (a->cmd_mode) {
        /* The message beside the line''',
     '''    if (a->cmd_mode && !GTY_SELECTING(a)) {
        /* The message beside the line'''),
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
