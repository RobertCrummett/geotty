SOURCE = 'src/render/render.c'
MUTATIONS = [
    ('the line drawn on the data side instead of the empty one',
     'if (hv[x]) continue;',
     'if (!hv[x]) continue;'),
    ('a boundary along one axis only',
     'int nx = x + HALO_OFF[k][0], ny = y + HALO_OFF[k][1];',
     'int nx = x + HALO_OFF[k][0], ny = y;'),
    ('every empty pixel painted, not just the edge',
     'if (!near) continue;',
     '(void)near;'),
    ('the mask never set, so nothing is ever an edge',
     'if (hout) hout[i] = 1;',
     '(void)0;'),
    ('the mask left over from the last frame',
     'if (have) memset(have, 0, (size_t)iw * (size_t)ih);',
     '(void)0;'),
]
