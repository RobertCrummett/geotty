"""tiff.c -- the container under every GeoTIFF, in four shapes at once.

geotiff.c had mutations and this, the layer beneath it, had none -- and this
is the layer that decides byte order, classic against BigTIFF, and whether a
tag's value sits inside the directory entry or somewhere else in the file.
Every one of those is a decision that produces a plausible wrong number
rather than a refusal, which is the kind this project cares about most.

What makes it testable is the writer in test_tiff.c, which builds the same
file in all four shapes -- classic and BigTIFF, LSB and MSB -- so a mutation
that gets one of the four wrong is caught by the other three disagreeing with
it.  A single-shape fixture would have let most of these through.

The entries below are the boundaries, not the arithmetic: the inline
threshold (4 bytes classic, 8 BigTIFF), where the value field starts (8 bytes
in, or 12), the entry stride (12 or 20) and the directory count width (2 or
8).  Each is a number that is right for one shape and wrong for the other,
and the file that exercises it is the one a writer somewhere actually
produces.
"""
SOURCE = 'src/data/tiff.c'
SUITE = 'tiff'
MUTATIONS = [
    # The inline threshold.  Four bytes fit inside a classic entry and eight
    # inside a BigTIFF one; using the classic bound for both sends BigTIFF
    # entries of five to eight bytes out of line, and reads the offset field
    # as though it held an offset when it holds the value.
    ('the classic inline bound used for BigTIFF as well',
     '        if (ts && bytes <= (t->big ? 8u : 4u)) {',
     '        if (ts && bytes <= 4u) {'),

    # Where the value field starts.  8 bytes into a classic entry (tag, type,
    # count = 2+2+4) and 12 into a BigTIFF one (2+2+8).  Wrong, an inline
    # value is read from the middle of the count.
    ('the inline value read from the wrong offset in a BigTIFF entry',
     '            memcpy(e->inl, p + (t->big ? 12 : 8), (size_t)bytes);',
     '            memcpy(e->inl, p + 8, (size_t)bytes);'),

    # The entry stride.  20 bytes in BigTIFF against 12, so every entry after
    # the first lands mid-field.
    ('every BigTIFF directory entry read at the classic stride',
     '    size_t   esz = t->big ? 20u : 12u;',
     '    size_t   esz = 12u;'),

    # The directory entry count: two bytes classic, eight BigTIFF.
    ('the BigTIFF entry count read as sixteen bits',
     '    count = t->big ? rd64(t, hdr) : (uint64_t)rd16(t, hdr);',
     '    count = (uint64_t)rd16(t, hdr);'),

    # The 64-bit read on a byte-swapped file.  The halves have to be
    # exchanged as well as each half swapped; doing only the inner swap gives
    # a number with its words the wrong way round -- which for a small offset
    # is an enormous one, and for a count is caught by the MAX_VALUES guard
    # rather than by arithmetic.
    ('the halves of a swapped 64-bit value not exchanged',
     '''    if (t->swap) {
        hi = rd32(t, p);
        lo = rd32(t, p + 4);
    } else {
        lo = rd32(t, p);
        hi = rd32(t, p + 4);
    }''',
     '''    lo = rd32(t, p);
    hi = rd32(t, p + 4);'''),

    # The 16-bit swap itself.  Without it every tag number, type and short
    # value in an MSB file is byte-reversed.
    ('16-bit values not swapped, so an MSB file reads as nonsense',
     '''    if (t->swap) v = (uint16_t)((v >> 8) | (v << 8));
    return v;''',
     '''    return v;'''),

    # SHORT is two bytes.  Claiming four makes every SHORT tag out of line
    # when it should be inline, and reads a value as an offset.
    ('SHORT sized as four bytes',
     '    case GTY_TIFF_SHORT: case GTY_TIFF_SSHORT:     return 2;',
     '    case GTY_TIFF_SHORT: case GTY_TIFF_SSHORT:     return 4;'),
]
