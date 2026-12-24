"""app.c -- the panel has a cursor, and y takes what it covers.

Reported from use: "the help docs ought to be navigatable with the cursor, so
the user can copy and paste text.  Navigate like in vim, but only support
simple text based movement ... The Inspect command, likewise, should allow
for copy and pasting.  That would increase the usefulness of those commands,
since often I want to copy that information elsewhere."

A panel is the one place in geotty holding text somebody wants to take away -- an
extent to paste into :goto, a projection for a report, a command about to be
typed.  The terminal's own drag-select cannot do it: mouse reporting is on,
so it needs a modifier, and it cannot reach what has scrolled past.

Two panels became one on the way, which is the part that removes code rather
than adding it.  The metadata screen was its own kind, dismissed by any key
and unable to scroll at all -- draw_info stopped at the last row and dropped
the rest with nothing said, so on a short window the extent and the
coordinate system were simply not there.  It is a kind of this pager now.

The motions are vim's plain ones and nothing else.  No operators, no search:
what this is for is reaching a line and taking it away, and every key that
does more is a key that could do something unexpected to the dataset behind
the panel.

Three things here are easy to get subtly wrong and each has a mutation.

The view follows the cursor rather than the cursor following the view.  j
moves the cursor and only scrolls when it must, which is what makes lining up
a line to copy possible at all -- the text must not move under the reader
until the cursor reaches the edge.

A selection's anchor is an *end*, not a start.  Selecting backward has to
give the same span as selecting forward, or half the ways of reaching a
piece of text quietly give a different piece.

And charwise is inclusive of the character under the cursor, because that is
what the block on screen covers.  Off by one here yanks a span one character
short of the highlight, which looks right until it is pasted.

g and G take the column with them, which the first version did not, and the
test is what found it: leaving the column made them Ctrl-Home rather than gg,
and made them the one pair whose result depends on what you were doing
before.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('the view no longer following the cursor, so j walks off the screen',
     '    if (a->help_cur < a->help_top) a->help_top = a->help_cur;\n'
     '    if (a->help_cur > a->help_top + rows - 1)\n'
     '        a->help_top = a->help_cur - rows + 1;',
     '    ;'),

    ('scrolling on every j again, so the text moves under the reader',
     '    if (a->help_cur < a->help_top) a->help_top = a->help_cur;\n'
     '    if (a->help_cur > a->help_top + rows - 1)\n'
     '        a->help_top = a->help_cur - rows + 1;',
     '    a->help_top = a->help_cur;'),

    ('the cursor unbounded, so G walks past the end of the text',
     '    a->help_cur = GTY_CLAMP(a->help_cur, 0, last_line);',
     '    ;'),

    ('a selection that only runs forward',
     '        if (lo > hi || (lo == hi && lo_col > hi_col)) {\n'
     '            int t = lo; lo = hi; hi = t;\n'
     '            t = lo_col; lo_col = hi_col; hi_col = t;\n'
     '        }\n'
     '    }\n'
     '    if (a->help_sel < 0 || a->help_linewise) {',
     '    }\n'
     '    if (a->help_sel < 0 || a->help_linewise) {'),

    ('charwise stopping one short of the highlight',
     '        if (i == hi) to = col_next(p, len, to);',
     '        ;'),

    ('a bare yank taking nothing instead of the line the cursor is on',
     '    if (a->help_sel < 0 || a->help_linewise) {',
     '    if (a->help_sel >= 0 && a->help_linewise) {'),

    ('V yanking as though it were v, so a line comes back part-way',
     '            a->help_linewise = ch == \'V\';',
     '            a->help_linewise = 0;'),

    ('Y taking the column with it rather than the whole line',
     '    case \'Y\': a->help_sel = a->help_cur;\n'
     '              a->help_linewise = 1;',
     '    case \'Y\': a->help_sel = a->help_cur;\n'
     '              a->help_linewise = 0;'),

    ('g leaving the column where it was, which makes it Ctrl-Home',
     '    case \'g\': a->help_cur = 0; a->help_col = 0; break;',
     '    case \'g\': a->help_cur = 0; break;'),

    ('q closing the panel out from under a selection',
     '        if (a->help_sel >= 0) {\n'
     '            a->help_sel = -1;\n'
     '            a->help_linewise = 0;\n'
     '            status(a, "selection cleared");\n'
     '        } else {\n'
     '            a->panel = GTY_PANEL_NONE;\n'
     '        }',
     '        a->panel = GTY_PANEL_NONE;'),

    ('a fresh panel keeping the cursor the last one left behind',
     '    a->help_cur = a->help_top;\n'
     '    a->help_col = 0;\n'
     '    a->help_sel = -1;',
     '    a->help_sel = -1;'),

    ('the remembered column no longer clamped onto a shorter line',
     '    if (a->help_col >= len) return col_prev(p, len);',
     '    if (0) return col_prev(p, len);'),
]
