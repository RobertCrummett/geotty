"""app.c -- a bare command answers with what it holds, not with its form.

The commands topic states the rule: "A command that is not a switch says
what it is when asked with no argument at all", and names five -- :cmap,
:zoom, :cell, :gfx, :mode.  Four obeyed it.  :zoom quoted its own usage
line and returned -1, and :range, which the rule covers just as plainly,
did the same.  exitcheck now reads that sentence out of the rendered
manual and asks each command it names, so the list cannot drift from the
prose.

What exitcheck cannot see is whether the answer is measured or merely
plausible.  A constant reads perfectly on a fresh view -- `range 0 .. 250`
is exactly right after `:range 0 250` -- so the test asks twice from two
different states, and the first mutation below is that failure exactly: it
passes the first assertion and is caught only by the second.

The third is the same trap in the other direction.  The scale is spelled
`N:1` below one and `1:N` above it, and a test of one direction cannot see
the branch for the other.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('range answers with a constant that is right once and wrong after',
     '            status(a, "range %.6g .. %.6g   (:range MIN MAX)",\n'
     '                   a->vmin, a->vmax);',
     '            status(a, "range %.6g .. %.6g   (:range MIN MAX)",\n'
     '                   0.0, 250.0);'),

    ('range goes back to quoting its form at somebody who typed nothing',
     '        if (!*rest) {\n'
     '            status(a, "range %.6g .. %.6g   (:range MIN MAX)",\n'
     '                   a->vmin, a->vmax);\n'
     '            return 0;\n'
     '        }',
     '        if (!*rest) {\n'
     '            status(a, "usage: range MIN MAX");\n'
     '            return -1;\n'
     '        }'),

    ('zoom always spells the ratio the one way, so 1:8 reads as 8:1',
     '            if (a->view.scale > 1.0)\n'
     '                status(a, "zoom 1:%.3g   (:zoom N:1 | SCALE | in|out [N])",\n'
     '                       a->view.scale);\n'
     '            else\n'
     '                status(a, "zoom %.3g:1   (:zoom N:1 | SCALE | in|out [N])",\n'
     '                       1.0 / a->view.scale);',
     '            status(a, "zoom %.3g:1   (:zoom N:1 | SCALE | in|out [N])",\n'
     '                   1.0 / a->view.scale);'),

    ('zoom refuses again, which is the defect the manual disagreed with',
     '        if (!*rest) {\n'
     '            if (a->view.scale > 1.0)',
     '        if (0 && !*rest) {\n'
     '            if (a->view.scale > 1.0)'),
]
