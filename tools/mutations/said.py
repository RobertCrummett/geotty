"""vector.c -- the text of a feature, on that feature and within bounds."""
SOURCE = 'src/data/vector.c'
SUITE = 'meta'
MUTATIONS = [
    ('the next feature\'s text at a boundary',
     'if (v->feat[mid].first <= point) lo = mid;',
     'if (v->feat[mid].first < point) lo = mid;'),
    ('a point past the last feature given its text',
     'return point < v->feat[lo].first + v->feat[lo].n ? v->said[lo] : NULL;',
     'return v->said[lo];'),
    ('no limit on what a feature says',
     'if (used >= sizeof s || had + used >= SAID_FEATURE) return;',
     'if (used >= sizeof s) return;'),
]
