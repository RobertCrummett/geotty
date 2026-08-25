"""mkraw.py -- a block of float32 and a .vrt header, for handing GDAL a
large raster to convert.

The benchmarks need a GeoTIFF that GDAL wrote, and GDAL needs something to
convert.  An ASCII grid is fine at 300x300 and absurd at 4096x4096 -- a
hundred megabytes of text to describe sixty-four of floats -- so this writes
the floats directly and a five-line VRT telling GDAL how to read them.

    python tools/mkraw.py src.raw 4096
    gdal_translate -co TILED=YES -co COMPRESS=DEFLATE -co PREDICTOR=3         src.raw.vrt deflate.tif

numpy is used here and nowhere in the program.  This is a bench harness, not
a dependency: nothing in src/ knows it exists.  See docs/TESTING.md.
"""

import io
import os
import sys

import numpy as np

out = sys.argv[1]
N = int(sys.argv[2]) if len(sys.argv) > 2 else 4096

y, x = np.mgrid[0:N, 0:N].astype(np.float32)
nx, ny = x / N, y / N

# Something with structure at several scales, like a gridded channel: broad
# trends, a lineament, and fine texture.  Not the same generator as mkraster,
# which is fine -- this only has to be realistic, not identical.
v = (60.0 * np.sin(nx * 6.0) * np.cos(ny * 5.0)
     + 25.0 * np.sin(nx * 23.0 + ny * 7.0)
     + 8.0 * np.sin(nx * 91.0) * np.cos(ny * 87.0)
     + 15.0 * np.exp(-40.0 * np.abs(ny - 0.35 - 0.15 * np.sin(nx * 6.28318))))
v = v.astype(np.float32)

# A nodata hole, so the reader's masking is exercised at scale too.
hole = ((x - N * 0.3) ** 2 + (y - N * 0.6) ** 2) < (N * 0.05) ** 2
v[hole] = -9999.0

v.tofile(out)

vrt = out + ".vrt"
io.open(vrt, "w", newline="\n").write(
    '<VRTDataset rasterXSize="%d" rasterYSize="%d">\n'
    '  <SRS>EPSG:32755</SRS>\n'
    '  <GeoTransform>500000.0, 25.0, 0.0, 7100000.0, 0.0, -25.0</GeoTransform>\n'
    '  <VRTRasterBand dataType="Float32" band="1" subClass="VRTRawRasterBand">\n'
    '    <SourceFilename relativeToVRT="1">%s</SourceFilename>\n'
    '    <ImageOffset>0</ImageOffset>\n'
    '    <PixelOffset>4</PixelOffset>\n'
    '    <LineOffset>%d</LineOffset>\n'
    '    <ByteOrder>LSB</ByteOrder>\n'
    '    <NoDataValue>-9999</NoDataValue>\n'
    '  </VRTRasterBand>\n'
    '</VRTDataset>\n' % (N, N, os.path.basename(out), 4 * N))

print("wrote %s (%d MB) and %s" % (out, os.path.getsize(out) // (1 << 20), vrt))
