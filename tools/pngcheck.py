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
    elif typ == b'IDAT':
        idat += body
    pos += 12 + ln

w, h, depth, colour, comp, filt, inter = hdr
assert (depth, colour, comp, filt, inter) == (8, 2, 0, 0, 0), hdr

# zlib checks the Adler-32 for us and raises if it is wrong.
raw = zlib.decompress(idat)
assert len(raw) == h * (1 + w * 3), "%d bytes, expected %d" % (
    len(raw), h * (1 + w * 3))
seen = set()
for y in range(h):
    f = raw[y * (1 + w * 3)]
    assert f in (0, 1), "row %d uses filter %d" % (y, f)
    seen.add(f)

print("ok  %dx%d  filters %s -- every chunk CRC matches zlib, and zlib "
      "inflated the stream, which means it accepted the Adler-32"
      % (w, h, sorted(seen)))
