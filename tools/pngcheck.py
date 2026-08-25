"""Read a PNG scintilla wrote, with somebody else's decoder.

Our own test checks the structure and both checksums against a reference
implementation written beside it.  This does the other half: zlib inflates
the image data, and if the Adler-32 in the stream is wrong zlib says so --
which is a check we cannot write ourselves without writing zlib.
"""
import struct
import sys
import zlib

path = sys.argv[1]
d = open(path, 'rb').read()

assert d[:8] == b'\x89PNG\r\n\x1a\n', "not a PNG signature"

pos = 8
idat = b''
plte = None
hdr = None
while pos < len(d):
    (ln,) = struct.unpack('>I', d[pos:pos + 4])
    typ = d[pos + 4:pos + 8]
    body = d[pos + 8:pos + 8 + ln]
    (crc,) = struct.unpack('>I', d[pos + 8 + ln:pos + 12 + ln])
    want = zlib.crc32(typ + body) & 0xffffffff
    assert crc == want, "%s chunk CRC is %08x, zlib says %08x" % (
        typ.decode(), crc, want)
    if typ == b'IHDR':
        hdr = struct.unpack('>IIBBBBB', body)
    elif typ == b'PLTE':
        plte = body
    elif typ == b'IDAT':
        idat += body
    pos += 12 + ln

w, h, depth, colour, comp, filt, inter = hdr
assert depth == 8 and comp == 0 and filt == 0 and inter == 0, hdr
assert colour in (2, 3), "colour type %d, expected 2 (RGB) or 3 (palette)" % colour

# Colour type 3 is one byte a pixel indexing a table; 2 is three bytes.
bpp = 1 if colour == 3 else 3
if colour == 3:
    assert plte, "colour type 3 with no PLTE chunk"
    assert len(plte) % 3 == 0 and 0 < len(plte) <= 768, \
        "PLTE is %d bytes" % len(plte)
else:
    assert plte is None, "colour type 2 with a PLTE chunk"

# zlib checks the Adler-32 for us and raises if it is wrong.
raw = zlib.decompress(idat)
assert len(raw) == h * (1 + w * bpp), "%d bytes, expected %d" % (
    len(raw), h * (1 + w * bpp))
seen = set()
for y in range(h):
    f = raw[y * (1 + w * bpp)]
    assert f in (0, 1), "row %d uses filter %d" % (y, f)
    seen.add(f)

if colour == 3:
    # An index past the end of the table is a picture nobody can draw.  Most
    # decoders paint it black rather than complain, which is exactly the kind
    # of quiet wrongness worth an explicit check.
    entries = len(plte) // 3
    for y in range(h):
        row = raw[y * (1 + w) + 1:(y + 1) * (1 + w)]
        bad = max(row) if row else 0
        assert bad < entries, \
            "row %d indexes palette entry %d of %d" % (y, bad, entries)
    # "entries", not "colours": the count below says how many were actually
    # drawn, and a table with more entries than the picture uses is a real
    # and separate thing to be able to see.
    kind = "palette, %d entries" % entries
else:
    kind = "truecolour"

# Everything above checks the container: the chunks, the CRCs, the Adler-32,
# the palette indices.  All of it passes on a picture of nothing.  A frame
# that came out blank -- a view panned off the raster, a colormap that
# collapsed, a renderer that stopped -- is a well-formed PNG, and this said
# "ok" about it.  A tool that produces a verdict has to be unable to produce a
# good one from nothing.
bpp = 1 if colour == 3 else 3
stride = w * bpp
flat = bytearray()
prev = bytearray(stride)
pos = 0
for y in range(h):
    f = raw[pos]
    pos += 1
    line = bytearray(raw[pos:pos + stride])
    pos += stride
    for i in range(stride):
        a = line[i - bpp] if i >= bpp else 0
        b = prev[i]
        c = prev[i - bpp] if i >= bpp else 0
        if f == 1:
            line[i] = (line[i] + a) & 255
        elif f == 2:
            line[i] = (line[i] + b) & 255
        elif f == 3:
            line[i] = (line[i] + (a + b) // 2) & 255
        elif f == 4:
            p = a + b - c
            pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
            pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
            line[i] = (line[i] + pr) & 255
    flat += line
    prev = line

distinct = len(set(bytes(flat[i:i + bpp]) for i in range(0, len(flat), bpp)))
assert distinct > 4, (
    "the picture has %d distinct colour%s -- this is a well-formed PNG of "
    "nothing, and every check above passes on it"
    % (distinct, "" if distinct == 1 else "s"))

print("ok  %dx%d  %s  %d colours drawn  filters %s -- every chunk CRC matches "
      "zlib, and zlib inflated the stream, which means it accepted the "
      "Adler-32" % (w, h, kind, distinct, sorted(seen)))
