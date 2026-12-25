"""Write tests/codec_fixtures.h: streams the ZSTD and LERC decoders are held to.

    python tools\\mkcodecfixtures.py ZSTD.DLL LERC.DLL > tests\\codec_fixtures.h

The streams come from the reference encoders and the samples from a formula
that is written twice, here and in tests/test_zstd.c and tests/test_lerc.c,
so nothing in the chain is this decoder agreeing with itself.  ZSTD.DLL is
the library GDAL ships with (zstd_w64.dll here).  LERC.DLL is
github.com/Esri/lerc built as it stands -- GDAL links it in without letting
anybody call it:

    g++ -O2 -shared -static -DLERC_EXPORTS -o lerc.dll *.cpp Lerc1Decode/*.cpp
"""
import ctypes as C
import struct
import sys

if len(sys.argv) != 3:
    sys.exit(__doc__)
Z = C.CDLL(sys.argv[1])
L = C.CDLL(sys.argv[2])


class Rand:
    """The C library's old example generator, which any language can be."""
    def __init__(self, seed):
        self.x = seed

    def __call__(self):
        self.x = (self.x * 1103515245 + 12345) & 0x7fffffff
        return self.x >> 16


# --------------------------------------------------------------- the data

def skewed(r):
    """0 half the time, 1 a quarter, 2 an eighth ..."""
    v, k = r(), 0
    while k < 14 and not v & 1:
        v >>= 1
        k += 1
    return k


WORDS = (b'north ', b'south ', b'easting ', b'gamma ', b'of ', b'potassium ',
         b'thorium ', b'uranium ')


def data(kind, n):
    r = Rand(kind + 1)
    out = bytearray()
    if kind == 0:                       # noise: stored as it is
        while len(out) < n:
            out.append(r() & 255)
    elif kind == 1:                     # one byte, over and over
        out = bytearray(b'\x07' * n)
    elif kind == 2:                     # few symbols: Huffman
        while len(out) < n:
            out.append(65 + skewed(r))
    elif kind == 3:                     # words: sequences
        while len(out) < n:
            out += WORDS[r() & 7]
    elif kind == 4:                     # a sixteen-bit profile
        v = 1000
        while len(out) < n:
            v += r() % 7 - 3
            out += struct.pack('<h', v)
    elif kind == 6:                     # three columns, each repeating at its
        while len(out) < 100:           # own distance: the third repeat offset
            out.append(r() & 255)
        while len(out) < n:
            d = (17, 43, 91)[r() % 3]
            for _ in range(5 + r() % 6):
                out.append(out[-d])
            out.append(r() & 255)
    else:                               # long repeats, then something new in
        while len(out) < n:             # the second block
            i = len(out)
            out.append(65 + skewed(r) if i < 1500 or i >= 131500
                       else out[i - 1500])
    return bytes(out[:n])


# ------------------------------------------------------------------- zstd

Z.ZSTD_createCCtx.restype = C.c_void_p
Z.ZSTD_CCtx_setParameter.argtypes = [C.c_void_p, C.c_int, C.c_int]
Z.ZSTD_compress2.argtypes = [C.c_void_p, C.c_void_p, C.c_size_t, C.c_char_p,
                             C.c_size_t]
Z.ZSTD_compress2.restype = C.c_size_t


def zstd(b, level, checksum):
    ctx = Z.ZSTD_createCCtx()
    Z.ZSTD_CCtx_setParameter(ctx, 100, level)
    Z.ZSTD_CCtx_setParameter(ctx, 201, checksum)
    buf = C.create_string_buffer(len(b) + 1000)
    n = Z.ZSTD_compress2(ctx, buf, len(buf), b, len(b))
    assert n <= len(buf)
    return buf.raw[:n]


# ------------------------------------------------------------------- lerc

TYPES = 'bBhHiIfd'
L.lerc_encodeForVersion.argtypes = [
    C.c_char_p, C.c_int, C.c_uint] + [C.c_int] * 5 + [
    C.c_char_p, C.c_double, C.c_void_p, C.c_uint, C.POINTER(C.c_uint)]


def lerc(vals, version, t, depth, w, h, bands, masks, mask, err):
    raw = struct.pack('<%d%s' % (len(vals), TYPES[t]), *vals)
    buf = C.create_string_buffer(len(raw) * 2 + 4096)
    n = C.c_uint()
    rc = L.lerc_encodeForVersion(raw, version, t, depth, w, h, bands, masks,
                                 mask, err, buf, len(buf), C.byref(n))
    assert rc == 0, rc
    return buf.raw[:n.value]


def shape(kind, x, y, m, r):
    """The value of sample m of a pixel; the C is in test_lerc.c."""
    if kind == 0:
        return (x * x + 3 * y * y) // 40 % 100 + 5 * m
    if kind == 1:
        return skewed(r) * 3
    if kind == 2:
        return (x // 5 + y // 7) % 3 * 700
    if kind == 3:
        return r() % 32749
    if kind == 4:
        return 37 + m
    return r() % 97                     # kind 5's first; image() has the rest


def hole(x, y):
    return (x + y // 3) % 7 < 2


def image(kind, w, h, depth):
    r = Rand(kind + 1)
    out = []
    for y in range(h):
        for x in range(w):
            for m in range(depth):
                # Kind 5 is samples that follow one another within a pixel.
                if kind == 5 and m:
                    out.append(out[-1] + 2 + (x + m) % 2)
                else:
                    out.append(shape(kind, x, y, m, r))
    return out


def fibonacci():
    """Counts that force a Huffman tree as deep as it can be: the code for
    the rarest is fourteen bits, past the decoder's table."""
    counts = [1, 1]
    while len(counts) < 15:
        counts.append(counts[-1] + counts[-2])
    vals = [i * 11 % 251 for i, c in enumerate(counts) for _ in range(c)]
    r = Rand(9)
    for i in range(len(vals) - 1, 0, -1):
        j = r() % (i + 1)
        vals[i], vals[j] = vals[j], vals[i]
    return vals


def emit(name, b):
    print('static const uint8_t %s[%d] = {' % (name, len(b)))
    for i in range(0, len(b), 13):
        print('    ' + ' '.join('0x%02x,' % c for c in b[i:i + 13]))
    print('};\n')


print('/* codec_fixtures.h -- written by tools/mkcodecfixtures.py, which says\n'
      ' * where the streams come from.  Not to be edited by hand. */\n'
      '#ifndef GTY_CODEC_FIXTURES_H\n#define GTY_CODEC_FIXTURES_H\n\n'
      '#include <stdint.h>\n')
for name, kind, n, level, ck in (
        ('ZS_NOISE', 0, 60, 3, 1), ('ZS_SAME', 1, 70000, 3, 0),
        ('ZS_FEW', 2, 200, 3, 0), ('ZS_FEW4', 2, 2400, 1, 1),
        ('ZS_WORDS', 3, 3000, 19, 1), ('ZS_PROFILE', 4, 1200, 9, 0),
        ('ZS_THREE', 6, 600, 19, 0), ('ZS_TWO', 5, 134000, 3, 1)):
    emit(name, zstd(data(kind, n), level, ck))

W, H = 30, 26
MASK = bytes(0 if hole(x, y) else 1 for y in range(H) for x in range(W))
for name, kind, version, t, depth, masked, err in (
        ('LE_DELTA', 0, 4, 1, 1, 1, 0), ('LE_PLAIN', 1, 4, 0, 1, 0, 0),
        ('LE_FLOAT', 0, 4, 6, 1, 1, 0.01), ('LE_LUT', 2, 3, 2, 1, 0, 0),
        ('LE_RAW', 3, 4, 7, 1, 1, 0), ('LE_CONST', 4, 4, 5, 3, 1, 0),
        ('LE_DEEP', 0, 4, 3, 2, 0, 0), ('LE_RELATIVE', 5, 5, 4, 3, 1, 0),
        ('LE_ALPHA', 0, 4, 1, 3, 1, 0)):
    emit(name, lerc(image(kind, W, H, depth), version, t, depth, W, H, 1,
                    masked, MASK if masked else None, err))
# Three samples one after another, the second with nothing missing.
one = image(0, W, H, 1)
emit('LE_BANDS', lerc(one + [v + 5 for v in one] + [v + 10 for v in one], 4, 6,
                      1, W, H, 3, 3, MASK + b'\1' * (W * H) + MASK, 0.01))
emit('LE_LONG', lerc(fibonacci(), 4, 1, 1, 1596, 1, 1, 0, None, 0))
print('#endif /* GTY_CODEC_FIXTURES_H */')
