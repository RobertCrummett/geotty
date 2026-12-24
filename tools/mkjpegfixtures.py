"""mkjpegfixtures.py -- writes tests/jpeg_fixtures.h.

    python tools\\mkjpegfixtures.py

A decoder can only be tested against streams somebody else encoded, and
against what somebody else's decoder made of them.  These are libjpeg's on
both counts, by way of Pillow, and one whole GeoTIFF from GDAL.  Run once
and checked in; the suite needs neither program.

Needs Pillow, and gdal_translate and gdaladdo on PATH for the last fixture.
"""
import io
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile

from PIL import Image

OUT = os.path.join('tests', 'jpeg_fixtures.h')
parts = []


def emit(name, data, note):
    rows = []
    for i in range(0, len(data), 12):
        rows.append('    ' + ' '.join('0x%02x,' % b for b in data[i:i + 12]))
    parts.append('/* %s */\nstatic const uint8_t %s[] = {\n%s\n};\n'
                 % (note, name, '\n'.join(rows)))


def split(jpg):
    """A whole JPEG as a TIFF holds it: the tables, and everything else."""
    assert jpg[:2] == b'\xff\xd8'
    tables, rest, p = b'\xff\xd8', b'\xff\xd8', 2
    while p < len(jpg):
        assert jpg[p] == 0xff, p
        m = jpg[p + 1]
        if m == 0xda:                       # the scan runs to the end
            rest += jpg[p:]
            break
        n = struct.unpack('>H', jpg[p + 2:p + 4])[0]
        seg = jpg[p:p + 2 + n]
        if m in (0xdb, 0xc4):
            tables += seg
        else:
            rest += seg
        p += 2 + n
    return tables + b'\xff\xd9', rest


def ycc(jpg):
    """What libjpeg decodes it to, components as stored."""
    im = Image.open(io.BytesIO(jpg))
    if im.mode != 'L':
        im.draft('YCbCr', im.size)
        assert im.mode == 'YCbCr', im.mode
    return im.tobytes()


def save(im, **kw):
    b = io.BytesIO()
    im.save(b, 'JPEG', **kw)
    return b.getvalue()


# One component, one block wide by two: the smallest thing with every part.
w, h = 16, 16
g = Image.frombytes('L', (w, h), bytes((x * 13 + y * 7 + (x * y) % 11) & 255
                                       for y in range(h) for x in range(w)))
j = save(g, quality=90)
emit('JPG_GRAY', j, 'gray, 16x16, quality 90: %d bytes' % len(j))
emit('JPG_GRAY_OUT', ycc(j), 'what libjpeg decodes it to')

# Four blocks chosen for what the gentle pictures never contain: one that is
# a single flat value, so nothing but its first coefficient is sent; one that
# is the last of the sixty-four patterns a block is made of and nothing else,
# so the encoder has to say "sixteen zeros" three times to reach it; another
# flat one; and a slope.
#
# The second was a one-pixel checkerboard at first, on the idea that a
# checkerboard is the highest frequency there is.  It is not one pattern but
# sixteen of them, there was no run of sixteen zeros anywhere in the stream,
# and the mutation that miscounts such a run passed.
w, h = 16, 16


def edge(x, y):
    if x < 8 and y < 8:
        return 200
    if x >= 8 and y < 8:
        return int(round(128 + 110 * math.cos((2 * (x - 8) + 1) * 7 * math.pi / 16)
                         * math.cos((2 * y + 1) * 7 * math.pi / 16)))
    if x < 8:
        return 30
    return x * 12 + y * 3


g = Image.frombytes('L', (w, h), bytes(edge(x, y) for y in range(h)
                                       for x in range(w)))
j = save(g, quality=95)
emit('JPG_EDGE', j, 'gray, 16x16: flat, one pattern, flat, slope: %d bytes'
     % len(j))
emit('JPG_EDGE_OUT', ycc(j), 'what libjpeg decodes it to')

# Three components, none subsampled, so there is no upsampling to differ in.
w, h = 16, 16
c = Image.frombytes('RGB', (w, h), bytes(
    v for y in range(h) for x in range(w)
    for v in (x * 16, y * 16, 255 - x * 8 - y * 8)))
j = save(c, quality=95, subsampling=0)
emit('JPG_444', j, 'color 4:4:4, 16x16, quality 95: %d bytes' % len(j))
emit('JPG_444_OUT', ycc(j), 'libjpeg, as Y Cb Cr')
t, r = split(j)
emit('JPG_444_TABLES', t, 'the same stream as a TIFF keeps it: its tables')
emit('JPG_444_REST', r, '... and the rest, with no tables in it')

# Chroma at half size each way, a size that is not a whole number of 16x16
# units, and a restart marker every two of them.
w, h = 40, 24
c = Image.frombytes('RGB', (w, h), bytes(
    v for y in range(h) for x in range(w)
    for v in (x * 6, y * 10, 200 - x * 2 - y * 3)))
j = save(c, quality=92, subsampling=2, restart_marker_blocks=2)
assert b'\xff\xdd' in j and b'\xff\xd0' in j, 'no restart markers written'
emit('JPG_420', j, 'color 4:2:0, 40x24, restart every 2: %d bytes' % len(j))
emit('JPG_420_OUT', ycc(j), 'libjpeg, as Y Cb Cr, chroma smoothed')

# A kind this does not read.
j = save(c, quality=80, progressive=True)
emit('JPG_PROGRESSIVE', j, 'progressive: refused')

# A GeoTIFF as an aerial photograph arrives: JPEG tiles holding Y Cb Cr,
# the tables in a tag of their own, a transparency mask, and an overview
# of each -- so the directories run image, mask, overview, mask.
gt = shutil.which('gdal_translate')
ga = shutil.which('gdaladdo')
if not gt or not ga:
    sys.exit('gdal_translate and gdaladdo are needed for the last fixture')
tmp = tempfile.mkdtemp(prefix='geotty-jpegfix-')
w, h = 64, 48
src = os.path.join(tmp, 'src.tif')
Image.frombytes('RGBA', (w, h), bytes(
    v for y in range(h) for x in range(w)
    for v in (x * 4, y * 5, 128, 255))).save(src)
dst = os.path.join(tmp, 'photo.tif')
env = dict(os.environ, GDAL_TIFF_INTERNAL_MASK='YES')
subprocess.check_call([gt, '-q', '-b', '1', '-b', '2', '-b', '3',
                       '-mask', '4', '-co', 'COMPRESS=JPEG',
                       '-co', 'PHOTOMETRIC=YCBCR', '-co', 'TILED=YES',
                       '-co', 'BLOCKXSIZE=32', '-co', 'BLOCKYSIZE=32',
                       '-co', 'JPEG_QUALITY=92', src, dst], env=env)
subprocess.check_call([ga, '-q', '-r', 'average', dst, '2'], env=env)
data = open(dst, 'rb').read()
emit('TIF_JPEG_PHOTO', data,
     'GDAL: 64x48, R = 4x, G = 5y, B = 128; JPEG YCbCr tiles of 32, '
     'a mask, one overview: %d bytes' % len(data))
shutil.rmtree(tmp, ignore_errors=True)

with open(OUT, 'w', encoding='utf-8', newline='\n') as f:
    f.write('''/* jpeg_fixtures.h -- JPEG streams libjpeg wrote, and what it decodes them to.
 *
 * Generated by tools/mkjpegfixtures.py, with Pillow and GDAL, and checked
 * in.  A decoder tested against an encoder written beside it would agree
 * with it about any mistake they shared; these come from the library
 * nearly every JPEG in the world has been through.
 */
#ifndef GTY_JPEG_FIXTURES_H
#define GTY_JPEG_FIXTURES_H

#include <stdint.h>

''')
    f.write('\n'.join(parts))
    f.write('\n#endif /* GTY_JPEG_FIXTURES_H */\n')
print('wrote', OUT, os.path.getsize(OUT), 'bytes')
