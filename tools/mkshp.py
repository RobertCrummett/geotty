"""Write a small ESRI shapefile, for testing the reader against.

The reader is written from the specification; this is written from the
specification too, which would be circular if they were the same reading of
it.  They are not: this lays bytes down in the order the document lists them
and the reader takes them apart by offset, so a field at the wrong offset
fails here and passes there, or the other way about.  The check that closes
the circle is that the values come back out -- tests/test_vector.c stores a
value it computed and asserts geotty reports that number at that place.

    python tools\\mkshp.py points data\\stations.shp
    python tools\\mkshp.py lines  data\\flight.shp

Writes the .shp, its .dbf and a .prj beside it.
"""
import math
import os
import struct
import sys

NULL, POINT, POLYLINE = 0, 1, 3


def shp_header(shape_type, n_words, box):
    h = struct.pack('>iiiiiii', 9994, 0, 0, 0, 0, 0, n_words)
    h += struct.pack('<ii', 1000, shape_type)
    h += struct.pack('<4d', *box)
    h += struct.pack('<4d', 0, 0, 0, 0)          # Z and M ranges, unused
    assert len(h) == 100, len(h)
    return h


def write_points(path, pts):
    """pts: [(x, y, value)]"""
    recs = b''
    for i, (x, y, _v) in enumerate(pts):
        body = struct.pack('<i', POINT) + struct.pack('<2d', x, y)
        recs += struct.pack('>ii', i + 1, len(body) // 2) + body
    box = (min(p[0] for p in pts), min(p[1] for p in pts),
           max(p[0] for p in pts), max(p[1] for p in pts))
    data = shp_header(POINT, (100 + len(recs)) // 2, box) + recs
    open(path, 'wb').write(data)
    write_dbf(path[:-4] + '.dbf', ['VALUE', 'ELEV'],
              [[v, 100.0 + (i % 7)] for i, (_x, _y, v) in enumerate(pts)])


def write_lines(path, lines):
    """lines: [([(x, y)], value)]"""
    recs = b''
    allx = [p[0] for ln, _v in lines for p in ln]
    ally = [p[1] for ln, _v in lines for p in ln]
    for i, (pts, _v) in enumerate(lines):
        bx = (min(p[0] for p in pts), min(p[1] for p in pts),
              max(p[0] for p in pts), max(p[1] for p in pts))
        body = struct.pack('<i', POLYLINE)
        body += struct.pack('<4d', *bx)
        body += struct.pack('<ii', 1, len(pts))       # one part
        body += struct.pack('<i', 0)                  # it starts at 0
        for x, y in pts:
            body += struct.pack('<2d', x, y)
        recs += struct.pack('>ii', i + 1, len(body) // 2) + body
    box = (min(allx), min(ally), max(allx), max(ally))
    data = shp_header(POLYLINE, (100 + len(recs)) // 2, box) + recs
    open(path, 'wb').write(data)
    write_dbf(path[:-4] + '.dbf', ['LINE', 'HEIGHT'],
              [[v, 80.0 + (i % 5) * 3.0] for i, (_pts, v) in enumerate(lines)])


def write_dbf(path, names, rows):
    """names: [field_name]; rows: [[value, ...]] with one list per shape.

    More than one field on purpose.  A survey shapefile carries several --
    the line number, the terrain clearance, the survey it belongs to -- and
    a reader tested against a single-field table has never had to get the
    offsets right."""
    flen, fdec = 18, 6
    nf = len(names)
    hlen = 32 + 32 * nf + 1
    rlen = 1 + flen * nf
    hdr = struct.pack('<BBBB', 3, 125, 1, 1)
    hdr += struct.pack('<iHH', len(rows), hlen, rlen)
    hdr += b'\0' * 20
    fds = b''
    for name in names:
        fd = name.encode()[:10].ljust(11, b'\0')
        fd += b'N' + b'\0' * 4 + bytes([flen, fdec]) + b'\0' * 14
        assert len(fd) == 32, len(fd)
        fds += fd
    body = b''
    for vals in rows:
        body += b' '
        for v in vals:
            body += ('%*.*f' % (flen, fdec, v)).encode()[:flen].rjust(flen)
    open(path, 'wb').write(hdr + fds + b'\x0d' + body + b'\x1a')


PRJ = ('PROJCS["WGS_1984_UTM_Zone_50S",GEOGCS["GCS_WGS_1984",'
       'DATUM["D_WGS_1984",SPHEROID["WGS_1984",6378137.0,298.257223563]],'
       'PRIMEM["Greenwich",0.0],UNIT["Degree",0.0174532925199433]],'
       'PROJECTION["Transverse_Mercator"],AUTHORITY["EPSG","32750"]]')


def main():
    kind, path = sys.argv[1], sys.argv[2]
    d = os.path.dirname(path)
    if d and not os.path.isdir(d):
        os.makedirs(d)
    if kind == 'points':
        pts = []
        for i in range(600):
            x = 500000 + (i % 30) * 150.0
            y = 6500000 + (i // 30) * 150.0
            pts.append((x, y, 100.0 + 40.0 * math.sin(i / 17.0)))
        write_points(path, pts)
    elif kind == 'lines':
        lines = []
        for li in range(12):
            pts = [(500000 + li * 400.0, 6500000 + k * 50.0)
                   for k in range(120)]
            lines.append((pts, 10010.0 + li * 10))
        write_lines(path, lines)
    else:
        raise SystemExit('points or lines')
    open(path[:-4] + '.prj', 'w').write(PRJ)
    print('wrote %s and its .dbf and .prj' % path)


main()
