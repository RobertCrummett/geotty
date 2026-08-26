MUTATIONS = [
    ('the line drawn on the data side instead of the empty one',
     'if (hv[x]) continue;',
     'if (!hv[x]) continue;'),
    ('a boundary along one axis only',
     '''            if (!(x > 0     && hv[x - 1]) &&
                !(x + 1 < w && hv[x + 1]) &&
                !(y > 0     && hv[x - w]) &&
                !(y + 1 < h && hv[x + w]))''',
     '''            if (!(x > 0     && hv[x - 1]) &&
                !(x + 1 < w && hv[x + 1]))'''),
    ('every empty pixel painted, not just the edge',
     '''            if (!(x > 0     && hv[x - 1]) &&
                !(x + 1 < w && hv[x + 1]) &&
                !(y > 0     && hv[x - w]) &&
                !(y + 1 < h && hv[x + w]))
                continue;''',
     '            (void)0;'),
    ('the mask never set, so nothing is ever an edge',
     'if (hout) hout[i] = 1;',
     '(void)0;'),
    ('the mask left over from the last frame',
     'if (have) memset(have, 0, (size_t)iw * (size_t)ih);',
     '(void)0;'),
]
