SOURCE = 'src/render/hillshade.c'
MUTATIONS = [
    ('the azimuth measured counterclockwise from east, not clockwise from north',
     '''    *lx = sin(az) * cos(alt);
    *ly = cos(az) * cos(alt);''',
     '''    *lx = cos(az) * cos(alt);
    *ly = sin(az) * cos(alt);'''),
    ('the light put below the horizon',
     '*lz = sin(alt);',
     '*lz = -sin(alt);'),
    ('the gradient not negated, so slopes face the wrong way',
     'double s = (-gx * lx - gy * ly + lz) / len;',
     'double s = (gx * lx + gy * ly + lz) / len;'),
    ('the normal not normalized',
     'const double len = sqrt(1.0 + gx * gx + gy * gy);',
     'const double len = 1.0;'),
    ('the vertical exaggeration ignored',
     'const double gx = z * dz_deast, gy = z * dz_dnorth;',
     'const double gx = dz_deast, gy = dz_dnorth;'),
    ('an unlit face given a negative shade instead of none',
     'if (!(s > 0.0)) return 0.0;   /* NaN-safe: unlit, or nothing to light */',
     'if (s != s) return 0.0;'),
    ('the shade allowed past one',
     'return s > 1.0 ? 1.0 : s;',
     'return s;',
     'the shade is the dot product of two unit vectors, so it cannot exceed '
     'one -- the clamp guards the last bit of a double and nothing else, and '
     'no input reaches it'),
]
