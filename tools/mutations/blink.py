"""app.c -- the settings behind curve, wiggle and blink, and whose turn it is."""
SOURCE = 'src/app/app.c'
SUITE = 'looking'
MUTATIONS = [
    ('blinking behind the prompt',
     'if (!a->blink || a->nds < 2 || a->panel || a->cmd_mode) return;',
     'if (!a->blink || a->nds < 2 || a->panel) return;'),
    ('softened frames blinking against sharp ones',
     '    a->blink_side = !a->blink_side;\n    a->want_fine = 1;\n',
     '    a->blink_side = !a->blink_side;\n'),
    ('faster than is safe to look at', 'secs < 0.2 || secs > 10.0',
     'secs < 0.05 || secs > 10.0'),
    ('only the current dataset asked about its tiles',
     'if (gty_cache_take_arrivals(a->ds[i].cache)) any = 1;',
     'if (a->ds[i].cache == a->cache &&\n'
     '            gty_cache_take_arrivals(a->ds[i].cache)) any = 1;'),
    ('blink surviving a close',
     '    a->swipe = 0;\n    a->blink = 0;\n    a->ternary = 0;\n    if (a->diff)',
     '    a->swipe = 0;\n    a->ternary = 0;\n    if (a->diff)'),
    ('undo forgetting the traces',
     '    a->wiggle           = u->wiggle;\n', ''),
]
