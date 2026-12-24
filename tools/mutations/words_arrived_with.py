"""help.c -- the words a geophysicist arrives with.

:h limits is a good topic and its list of what geotty does not do stopped
short.  It named leveling and micro-leveling, tie-line adjustment, IGRF
and diurnal correction, upward and downward continuation, derivatives and
analytic signal, filtering, gridding and decimation -- and not
decorrugation, despike, reduction to the pole, pseudogravity or Euler
deconvolution.

A reader who typed one of those five got "no help for despike", which reads
as "this program has not heard of that" rather than "this program does not
do that".  The second is the answer, the topic already gives it, and the
search simply could not reach it.

Found by typing twenty trade words at geotty and reading what came back.

Written into the prose rather than routed there, which is the rule the CRS
topics already follow: a word the manual says is findable by every path at
once, and a word the manual does not say needs a row somebody has to keep
true.

The two spellings of micro-leveling are the exception and show why the
rule has one.  The manual hyphenates, the literature is at least as often
solid, and a hyphen is a word boundary to the search -- so "microleveling"
matches neither half, and no amount of prose fixes that without writing the
word twice.  That is what the synonym table is for.

"TMI" and "RTP" went into the syntax topic's magnetic line instead, because
that is what they are: what the data is called, not something geotty declines
to do.

The third mutation misspells the rows rather than deleting them.  Deleting
them leaves a bare `;` inside a struct initializer, which does not compile,
and mutate.py says "did not build" instead of scoring it -- a mutation that
cannot build is not a mutation, it is a gap wearing one's clothes.
"""
SOURCE = 'src/app/help.c'
MUTATIONS = [
    ('decorrugation and despike dropped from what geotty does not do',
     '"micro-leveling, tie-line adjustment, despike and decorrugation filters,\\n"',
     '"micro-leveling, tie-line adjustment,\\n"'),

    ('reduction to the pole dropped, so the commonest one is missing',
     '"IGRF and diurnal correction, upward and downward continuation, reduction\\n"\n'
     '"to the pole and pseudogravity, derivatives and analytic signal, Euler\\n"',
     '"IGRF and diurnal correction, upward and downward continuation,\\n"\n'
     '"derivatives and analytic signal, Euler\\n"'),

    ('the solid spelling of micro-leveling left to match neither half',
     '    { "microleveling", "leveling" },\n'
     '    { "microlevel",     "leveling" },',
     '    { "microlevelingx", "leveling" },\n'
     '    { "microlevelx",     "leveling" },'),

    ('what the magnetic data is called left out of the syntax topic',
     '"    :syntax magnetic        a signed residual field -- TMI, RTP\\n"',
     '"    :syntax magnetic        a signed residual field\\n"'),
]
