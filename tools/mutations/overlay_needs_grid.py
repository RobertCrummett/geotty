"""app.c -- an overlay that samples a grid, asked of a survey of readings.

:diff and :ternary already refuse this and say why -- "a difference samples
a grid; %s is readings -- try :swipe" -- because a dataset drawn from its
readings has no tiles to sample.  Contours trace a sampled grid and shading
differentiates one, so both carry that same requirement, and neither said
so: they confirmed the setting and drew nothing.

Worse for contours, which have a render-time report and gave the wrong
reason with it.  Measured on 22103_spec_a1.csv, 291,433 readings on 259
lines: at 1:44 the render says "has no contours: the view is too far out to
place them -- zoom in", and at 8:1 that sentence has gone and there are
still no contours.  Advice that stops the complaint and changes nothing is
worse than silence, because it reads as progress.

Two exemptions, and one is mutated too: `off` and the `?` query stay
allowed on any dataset, so a session or a --cmd can turn an overlay off
without knowing what is open.  A guard that refused those would break
reloading any session written while a survey was current.

`what` is the whole subject and verb because "contours sample" and
"shading samples" do not agree in number.
"""
SOURCE = 'src/app/app.c'
MUTATIONS = [
    ('contours confirmed on a survey again, and drawn nowhere',
     '    if (!a->cmd_query && strcmp(rest, "off") != 0 &&\n'
     '        needs_a_grid(a, "contours sample"))\n'
     '        return -1;',
     '    if (0 && !a->cmd_query && strcmp(rest, "off") != 0 &&\n'
     '        needs_a_grid(a, "contours sample"))\n'
     '        return -1;'),

    ('shading likewise',
     '    if (!a->cmd_query && strcmp(rest, "off") != 0 &&\n'
     '        needs_a_grid(a, "shading samples"))\n'
     '        return -1;',
     '    if (0 && !a->cmd_query && strcmp(rest, "off") != 0 &&\n'
     '        needs_a_grid(a, "shading samples"))\n'
     '        return -1;'),

    ('off refused as well, so a session could not turn contours off',
     '    if (!a->cmd_query && strcmp(rest, "off") != 0 &&\n'
     '        needs_a_grid(a, "contours sample"))\n'
     '        return -1;',
     '    if (!a->cmd_query &&\n'
     '        needs_a_grid(a, "contours sample"))\n'
     '        return -1;'),

    ('the reason said and the command allowed anyway',
     '    status(a, "%s a grid; %s is readings -- gdal_grid makes one",\n'
     '           what, v);\n'
     '    return 1;',
     '    status(a, "%s a grid; %s is readings -- gdal_grid makes one",\n'
     '           what, v);\n'
     '    return 0;'),
]
