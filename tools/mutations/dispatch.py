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
     '            if (rc <= 0) return rc;\n        }\n    }',
     '            if (rc < 0) return rc;\n        }\n    }'),
    # A switch with no argument flips.  :contour and :grid each read the
    # bare form twice -- a block of their own and then on_off -- and the
    # first hid the second, so only one of the two was ever run.
    ('the bare :contour turns contours on rather than flipping them',
     'want = on_off(rest, a->contour);', 'want = on_off(rest, 0);'),
    ('the bare :grid turns the grid on rather than flipping it',
     'want = on_off(rest, a->grid);', 'want = on_off(rest, 0);'),
]
