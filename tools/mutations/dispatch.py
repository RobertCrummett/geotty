"""app.c -- the command groups, and whether every one of them is reached.

The dispatch used to be a chain of calls threaded through the inline command
bodies; it is now a table.  The failure a table makes possible and a chain
does not is a group left out of it, which is silent at the compiler -- the
function is still defined, still `static`, and MSVC's unreferenced-static
warning is off in this build.  Every entry is dropped here in turn.

Dropping the last entry is not the same test as dropping the first: the loop
runs to the end of the array either way, so what is really being checked is
that the suite exercises at least one command from every group.
"""
SOURCE = 'src/app/app.c'


def drop(group):
    return ('cmd_%s left out of the table' % group,
            'cmd_%s,' % group, '')


MUTATIONS = [
    # A line measured at level-0 spacing whatever level the values come
    # from.  Zoomed out to level 2 a line of 1600 samples was read as
    # 1601 points, four to every distinct reading there is -- the fault
    # region_measure's own comment says it fixed, still there at every
    # level but the first, and a box and a line meaning different things
    # by the same `n` on the same status line.
    ('a line measured at a finer spacing than it is read at',
     '        double dx = (a->cur_x - a->anchor_x) / (double)((int64_t)1 << lev);',
     '        double dx = (a->cur_x - a->anchor_x);'),

    ('the same in the other direction',
     '        double dy = (a->cur_y - a->anchor_y) / (double)((int64_t)1 << lev);',
     '        double dy = (a->cur_y - a->anchor_y);'),

    # And the post at the far end of the fence, dropped: N panels need
    # N+1 posts, and a line that stops one reading short of its own end
    # is a profile missing its last sample.
    ('the reading at the end of the line, dropped',
     '        int want = (int)(sqrt(dx * dx + dy * dy) + 1.5);',
     '        int want = (int)(sqrt(dx * dx + dy * dy) + 0.5);'),

    # A composite that samples, let loose on a dataset that is drawn.
    # :swipe and :layers hand each dataset to its own renderer, so a
    # survey of readings appears; :ternary and :diff combine samples per
    # pixel and there is nothing to combine.  Both used to compose a black
    # screen and write "ternary" on the status line: 4,557 lit pixels of
    # 990,000, against 220,286 for one of the same channels alone.
    ('a ternary composed from readings there are none of',
     '            const char *v = drawn_not_sampled(a, THREE, 3);',
     '            const char *v = NULL;'),

    ('a difference composed from readings there are none of',
     '            v = drawn_not_sampled(a, ix, 2);',
     '            v = NULL;'),

    # And the guard put where it does not belong.  :swipe and :layers
    # draw each dataset through its own renderer, so a survey of
    # readings appears in both; a guard copied to them would refuse
    # the two composites that work.  Written this way round because
    # the obvious form -- refuse every dataset -- came back
    # caught-by-crash, which proves the property is measured without
    # saying by what.  This one fails cleanly, on the check that
    # swipe still turns on over a vector.
    ('the guard copied to a composite that draws',
     '        if (a->nds < 2) {\n            status(a, \"swipe needs two datasets open\");\n            return -1;',
     '        if (a->nds < 2 || gty_raster_vector(a->raster)) {\n            status(a, \"swipe needs two datasets open\");\n            return -1;'),

    ('the last command\'s message left standing over the new line',
     '''       what is being typed now. */
    a->status[0] = 0;
}''',
     '''       what is being typed now. */
}'''),

    ('a layer nowhere near the others reported as ordinary',
     '''        if (e.xmax <= base.xmin || e.xmin >= base.xmax ||
            e.ymax <= base.ymin || e.ymin >= base.ymax)
            n++;''',
     '''        (void)e; (void)base;'''),

    # Re-anchored when Tab learned to complete words as well as paths: the
    # decision moved out of complete_path and into complete_arg, which is
    # now the one place that says what an argument is.
    ('a path completed for every verb, file or not',
     '''    for (i = 0; TAKES_FILE[i]; i++)
        if (strcmp(cmd->name, TAKES_FILE[i]) == 0) {
            complete_path(a, arg);
            return;
        }''',
     '''    complete_path(a, arg);
    return;'''),

    ('the completion stops at the first candidate rather than where they agree',
     '''    common = strlen(names[0]);
    for (i = 1; i < n; i++) {''',
     '''    common = strlen(names[0]);
    for (i = 1; i < 1; i++) {'''),

    ('j and k the same way through the stack',
     "    case 'j': layers_place(a, a->cur - n); return 1;",
     "    case 'j': layers_place(a, a->cur + n); return 1;"),

    ('a count ignored in layer mode',
     '''static int layer_key(gty_app *a, int ch, int mods, int count)
{
    int n = count > 0 ? count : 1;''',
     '''static int layer_key(gty_app *a, int ch, int mods, int count)
{
    int n = 1; (void)count;'''),

    ('the panel left standing when the mode is left',
     '''    a->mode = GTY_MODE_MOVE;
    if (a->panel == GTY_PANEL_HELP && a->help_kind == GTY_HELP_LAYERS)
        a->panel = GTY_PANEL_NONE;''',
     '''    a->mode = GTY_MODE_MOVE;'''),

    ('the stale snapshot noted back after a reorder',
     '''    a->n_undo = a->n_redo = 0;
    a->undo_skip = 1;
    if (a->diff) borrow_diff(a);''',
     '''    a->n_undo = a->n_redo = 0;
    if (a->diff) borrow_diff(a);'''),

    ('a stated zoom corrected like a watched view',
     '''           terminal's real cell arrived after startup. */
        a->fb_cell_w = 0;
        /* after_move clamps''',
     '''           terminal's real cell arrived after startup. */
        /* after_move clamps'''),

    drop('scale'), drop('move'), drop('dataset'), drop('picture'),
    drop('meta'), drop('select'), drop('diag'), drop('session'),
    drop('buffers'),
    drop('contour'), drop('grid'), drop('frame'), drop('hillshade'),
    # The loop stops at the first group that owns the verb.  Running on --
    # letting a later group see a verb an earlier one has already handled --
    # is caught only if two groups can both claim something, and none can;
    # what this really checks is that a handled command is not run twice.
    ('a group that handled the verb does not stop the search',
     '            if (rc > 0) continue;',
     '            if (rc >= 0) continue;'),
    # The bare form turns a switch on, so `now` no longer decides anything
    # for it -- these two used to mutate `now` and would now change only
    # what `:contour?` and `:grid?` answer.  Rewritten to break that
    # instead, which is the property `now` still carries.
    ('the bare :contour asks about the wrong state',
     'want = on_off(a, rest, a->contour);', 'want = on_off(a, rest, !a->contour);'),
    ('the bare :grid asks about the wrong state',
     'want = on_off(a, rest, a->grid);', 'want = on_off(a, rest, !a->grid);'),

    # Reachable with two matches and one name longer than the sixty
    # columns the list is budgeted at: the loop breaks before writing
    # anything and "+N more" prints the stack.  The sanitizer sees
    # nothing -- an uninitialized read is not an out-of-bounds one -- so
    # only an exact comparison of the answer catches it.
    ('the candidate list left uninitialized, so a long name prints stack',
     'char list[96] = "";',
     'char list[96];'),

    # The last command in the program that flipped rather than set.
    # on_off was wired to top-level verbs and this one sits under :grid,
    # so it went on toggling after every other switch had stopped.  Typed
    # twice it ended where it started.
    ('grid labels back to a toggle',
     '            a->grid_label = lwant;',
     '            a->grid_label = !a->grid_label;'),

    # A number that is not a number.  Each of these puts back one of the
    # three ways "nan" and "inf" used to get in, and each is silent: the
    # command is taken, the picture goes flat, and --cmd exits 0 having
    # promised to exit 1 when a command fails.  Measured at the time:
    # `--cmd "range nan nan" --render` wrote a 25 kB PNG of a flat purple
    # slab whose color bar read "nan" at both ends.
    ('nan and inf accepted wherever a number is read',
     '    if (!isfinite(v)) return -1;',
     ''),

    ('nan and inf accepted in the two-number forms',
     '''    if ((got >= 1 && !isfinite(*x)) || (got >= 2 && !isfinite(*y)))
        return -1;''',
     ''),

    # :zoom N:M has its own format and so its own guard.  A <= 0 is false
    # for a NaN, whichever way round it is asked.
    ('a zoom ratio that is not a ratio',
     '''            if (sscanf(rest, "%lf : %lf", &A, &B) != 2 ||
                !isfinite(A) || !isfinite(B) || A <= 0 || B <= 0) {''',
     '            if (sscanf(rest, "%lf : %lf", &A, &B) != 2 || A <= 0 || B <= 0) {'),

    # The four composites are exclusive, and :swipe used to establish that
    # above the parse -- so `:swipe off` turned a difference off for
    # nothing, and `:swipe sideways` turned it off and then refused.  The
    # parse now happens first; this puts back the unconditional clear.
    ('a swipe that clears the others even when it is being turned off',
     '''        if (want) {
            if (a->diff)    gty_app_command(a, "diff off");''',
     '''        if (1) {
            if (a->diff)    gty_app_command(a, "diff off");'''),

    # `shown` is read in one place, render_stack.  With the stack off the
    # plain path draws the current dataset without asking, so this said
    # "layer 1 hidden" over a picture that was byte-identical to the one
    # before it -- measured, two renders with the same file hash.
    ('a layer hidden where nothing reads the flag, said as though it were',
     '            if (!a->stack)',
     '            if (0)'),

    # And the other silence: a stack whose last visible layer has gone
    # renders the background and the color bar and nothing else.
    ('the last layer in a stack hidden without saying the picture is empty',
     '            else if (!vis)',
     '            else if (0)'),

    # The count behind a line's statistics.  Taking GTY_PROFILE_MAX points
    # whatever the line is makes n a count of points on a fixed ruler
    # rather than of readings -- "387 samples ... n=746", two counts of one
    # line, disagreeing, the smaller one first.  It also made the mean
    # depend on the zoom, because the oversampling did.
    ('a line measured on a fixed ruler rather than on its own samples',
     '        int want = (int)(sqrt(dx * dx + dy * dy) + 1.5);',
     '        int want = GTY_PROFILE_MAX;'),

    # "A command that is not a switch says what it is when asked with no
    # argument at all" -- the manual states that as a rule, and these two
    # did not follow it.  Both fell through to a bounds check and quoted
    # the range of a value nobody had typed.
    ('a bare :ds quoting bounds instead of saying where it is',
     '''        if (!*rest && strcmp(verb, "ds") == 0) {
            status(a, "%d/%d  %s", a->cur + 1, a->nds, a->raster->name);
            return 0;
        }''',
     ''),

    ('a bare :band quoting bounds instead of naming the band',
     '''            else
                status(a, "band %d of %d   (:band N or NAME, Ctrl-N/P)",
                       a->raster->band + 1, a->raster->nbands);
            return 0;''',
     '''            else
                return -1;
            return 0;'''),

    # :h WORD used to dead-end at "no help for color" in front of a topic
    # called display that is about nothing else.  The reader has a word for
    # what they want to do, not the name this manual filed it under.
    ('a word that names no topic dead-ending again',
     '                if (help_search(a, topic) == 0) return 0;',
     ''),
]
