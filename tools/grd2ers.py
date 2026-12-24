"""Geosoft binary grid (.grd) -> flat float32 + an ER Mapper header geotty reads.

A stopgap so a real file can be looked at today.  The reader belongs in geotty;
this is here to prove the decode against the file before that is written.

Layout, as read out of Abitibi_QC_ON_50m_mag_res_mask.GRD:

  0    int32  ES     element size; +1024 means the data is compressed
  4    int32  SF     1 = signed integer, 2 = IEEE float (inferred)
  8    int32  NE     elements per vector (columns)
  12   int32  NV     vectors (rows)
  16   int32  KX     1 = vectors run along +x
  20   double DE     x spacing
  28   double DV     y spacing
  36   double X0     center of the first cell of the first vector
  44   double Y0
  52   double ROT
  60   double ZBASE
  68   double ZMULT
  512  compressed grid, when ES has the 1024 bit:
       512  int32  magic 0xf8e7d8c7
       516  int32  version (2)
       520  int32  nblocks
       524  int32  rows per block
       528  int64  offset[nblocks], absolute
       each block: the 8-byte Geosoft sentinel, two int32s, then a zlib
       stream that inflates to rows*NE*ES bytes.

The first vector is the southernmost, so the rows come out bottom-up and are
written the other way round.
"""
import io
import struct
import sys
import zlib

SENTINEL = bytes.fromhex('0f0efffe12345678')
DUMMY = struct.unpack('<f', bytes.fromhex('aec59df4'))[0]


def read_grd(path):
    b = io.open(path, 'rb').read()
    es, sf, ne, nv, kx = struct.unpack_from('<5i', b, 0)
    de, dv, x0, y0, rot, zbase, zmult = struct.unpack_from('<7d', b, 20)
    if kx != 1:
        raise SystemExit('KX %d: vectors do not run along +x' % kx)
    if rot != 0.0:
        raise SystemExit('ROT %g: a turned grid needs more than this' % rot)

    if es & 1024:
        esize = es & 1023
        magic, ver, nb, rpb = struct.unpack_from('<4i', b, 512)
        if ver != 2:
            raise SystemExit('compressed grid version %d' % ver)
        offs = struct.unpack_from('<%dq' % nb, b, 528)
        parts = []
        for o in offs:
            if b[o:o + 8] != SENTINEL:
                raise SystemExit('block at %d has no sentinel' % o)
            parts.append(zlib.decompressobj().decompress(b[o + 16:]))
        data = b''.join(parts)
    else:
        esize = es
        data = b[512:]

    want = ne * nv * esize
    if len(data) < want:
        raise SystemExit('%d bytes of samples, wanted %d' % (len(data), want))
    return dict(ne=ne, nv=nv, esize=esize, sf=sf, de=de, dv=dv, x0=x0, y0=y0,
                zbase=zbase, zmult=zmult, data=data[:want])


def main(src, base):
    g = read_grd(src)
    ne, nv, esize = g['ne'], g['nv'], g['esize']
    if not (esize == 4 and g['sf'] == 2):
        raise SystemExit('only 4-byte float grids so far (ES %d SF %d)'
                         % (esize, g['sf']))
    if g['zbase'] != 0.0 or g['zmult'] != 1.0:
        raise SystemExit('ZBASE/ZMULT are not the identity')

    stride = ne * esize
    out = io.open(base + '.bin', 'wb')
    for r in range(nv - 1, -1, -1):          # bottom-up on disk, top-down here
        out.write(g['data'][r * stride:(r + 1) * stride])
    out.close()

    # ERS registers the top-left corner of the top-left cell; Geosoft names
    # the center of the bottom-left one.
    left = g['x0'] - g['de'] / 2.0
    top = g['y0'] + (nv - 1) * g['dv'] + g['dv'] / 2.0
    hdr = ('DatasetHeader Begin\n'
           '\tVersion\t\t= "5.5"\n'
           '\tDataSetType\t= ERStorage\n'
           '\tDataType\t= Raster\n'
           '\tByteOrder\t= LSBFirst\n'
           '\tRasterInfo Begin\n'
           '\t\tCellType\t= IEEE4ByteReal\n'
           '\t\tNrOfLines\t= %d\n'
           '\t\tNrOfCellsPerLine = %d\n'
           '\t\tNrOfBands\t= 1\n'
           '\t\tNullCellValue\t= %.17g\n'
           '\t\tCellInfo Begin\n'
           '\t\t\tXdimension\t= %.17g\n'
           '\t\t\tYdimension\t= %.17g\n'
           '\t\tCellInfo End\n'
           '\t\tRegistrationCoord Begin\n'
           '\t\t\tEastings\t= %.10f\n'
           '\t\t\tNorthings\t= %.10f\n'
           '\t\tRegistrationCoord End\n'
           '\tRasterInfo End\n'
           'DatasetHeader End\n'
           % (nv, ne, DUMMY, g['de'], g['dv'], left, top))
    io.open(base + '.ers', 'w', newline='\n').write(hdr)
    print('%d x %d, %g m cells, top-left %.3f %.3f -> %s.ers'
          % (ne, nv, g['de'], left, top, base))


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
