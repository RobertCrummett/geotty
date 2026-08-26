"""gfx_text.c -- the two colours a character cell gets drawn in.

Six subpixels, two colours, one shape.  Both colours are colours the cell
holds, and they are the best such pair -- checked against an exhaustive
search over every pair, so there is a right answer rather than a plausible
one, and separately against the rule that neither may be a colour the cell
does not contain.

These are the ways of getting it slightly wrong that still produce a
picture: the right kind of colours, in the right places, with a few cells
drawn in something the data never held.  That last one is not cosmetic --
it is what put a small square at every corner where four samples met.

This file was rewritten when split_cell was.  The previous set targeted a
projection, a sort and a cut sweep that no longer exist, and every one of
its mutations reported SKIP -- a mutation file that matches nothing passes
with "0 mutations nothing noticed", which is a verdict from nothing.
"""
SOURCE = 'src/terminal/gfx_text.c'

MUTATIONS = [
    ('a tie broken by whichever pair came first',
     """            if (best < 0 || cost < best ||
                (cost == best && apart > wide)) {""",
     """            if (best < 0 || cost < best) {"""),

    ('a tie broken towards the pair closest together',
     'apart > wide', 'apart < wide'),

    # The whole point of the search: keep the first pair rather than the
    # best.  Still two real colours, still a plausible picture, and wrong
    # wherever the first pair is not the best one.
    ('the first pair kept instead of the best',
     '''            if (best < 0 || cost < best ||
                (cost == best && apart > wide)) {''',
     '            if (best < 0) {'),

    # And the same search run backwards.
    ('the worst pair kept instead of the best',
     '''            if (best < 0 || cost < best ||
                (cost == best && apart > wide)) {''',
     '            if (best < 0 || cost > best) {'),

    # Averaging the pair: the change this file exists to protect.  Both
    # colours become one, and it is a colour the cell need not hold -- which
    # is what drew the corner squares.
    ('the two colours averaged into one',
     '    for (k = 0; k < 3; k++) { fg[k] = px[ia][k]; bg[k] = px[ib][k]; }\n',
     '    for (k = 0; k < 3; k++) { fg[k] = (px[ia][k] + px[ib][k]) / 2;\n'
     '                              bg[k] = px[ib][k]; }\n'),

    # A subpixel put with the further of the two.  Same two colours, wrong
    # shape, and a picture that still looks like data.
    ('each subpixel drawn in the further of the two colours',
     '            if (dist2(px[k], px[ia]) <= dist2(px[k], px[ib]))\n',
     '            if (dist2(px[k], px[ia]) > dist2(px[k], px[ib]))\n'),

    # The near-uniform shortcut widened until it swallows cells with a real
    # edge in them.  This one flattens detail rather than misplacing it.
    ('the one-colour shortcut taken far too often',
     '    if (nu < 2 || far <= 12) {\n',
     '    if (nu < 2 || far <= 2000) {\n'),

    # Which group is called the foreground looks like a naming choice -- the
    # glyph inverts with it and the cell is the same two colours in the same
    # places.  It is not: the rule keeps a given pair landing the same way
    # round, so inverting it breaks the SGR runs, and the check on how many
    # bytes a frame costs notices.
    ('the foreground taken as the darker colour',
     '    if (lum_of(px[ia]) < lum_of(px[ib])) { int s = ia; ia = ib; ib = s; }\n',
     '    if (lum_of(px[ia]) >= lum_of(px[ib])) { int s = ia; ia = ib; ib = s; }\n'),
]
