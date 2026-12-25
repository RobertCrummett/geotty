r"""mkhdf5fixtures.py -- writes tests/hdf5_fixtures.h.

    python tools\mkhdf5fixtures.py C:\programs\gmt6\bin

A reader written from a specification can only be tested against files that
somebody else wrote, and there is one library that writes HDF5.  This drives
it, and the NetCDF library on top of it, through ctypes: no Python binding is
needed, only the two DLLs, which GMT and QGIS both carry.  Run once and
checked in; the suite needs neither.

Each file holds the same array, row * 100 + column, kept a different way, so
that one check does for all of them.  They are stored deflated, since an HDF5
file is mostly the room it leaves for itself.
"""
import ctypes as C
import os
import sys
import tempfile
import zlib

DLLS = sys.argv[1]
os.add_dll_directory(DLLS)
H = C.CDLL(os.path.join(DLLS, 'hdf5_w64.dll'))
N = C.CDLL(os.path.join(DLLS, 'netcdf4_w64.dll'))
OUT = os.path.join('tests', 'hdf5_fixtures.h')
NY, NX = 20, 30
UNLIMITED = (1 << 64) - 1
hid, hsize = C.c_int64, C.c_uint64
H.H5open()


def h5(name, *args):
    """Calls H5<name>; integers are identifiers unless they come wrapped."""
    f = getattr(H, 'H5' + name)
    f.restype = hid
    r = f(*[hid(a) if isinstance(a, int) else a for a in args])
    # Everything but a create answers an int, which arrives here unextended.
    if C.c_int32(r).value < 0 and r >> 32 in (0, -1):
        raise RuntimeError(name)
    return r


def ident(name):
    return hid.in_dll(H, name).value


def dims(x):
    return (hsize * len(x))(*x)


def value(y, x):
    return y * 100 + x


def create(path, low, userblock=0):
    fa = h5('Pcreate', ident('H5P_CLS_FILE_ACCESS_ID_g'))
    h5('Pset_fclose_degree', fa, C.c_int(3))     # closing it closes the rest
    h5('Pset_libver_bounds', fa, C.c_int(low), C.c_int(3))
    fc = h5('Pcreate', ident('H5P_CLS_FILE_CREATE_ID_g'))
    if userblock:
        h5('Pset_userblock', fc, hsize(userblock))
    return h5('Fcreate', path.encode(), C.c_uint(2), fc, fa)


def dataset(at, name, shape=(NY, NX), chunks=None, most=None, filters='',
            kind='H5T_STD_I16LE_g', compact=False, early=False, rows=None,
            cols=None, fill=None):
    """`rows` and `cols` limit what is written; the rest is left to `fill`."""
    p = h5('Pcreate', ident('H5P_CLS_DATASET_CREATE_ID_g'))
    if chunks:
        h5('Pset_chunk', p, C.c_int(len(chunks)), dims(chunks))
    if compact:
        h5('Pset_layout', p, C.c_int(0))
    if early:
        h5('Pset_alloc_time', p, C.c_int(1))
    for f in filters:
        if f == 's':
            h5('Pset_shuffle', p)
        elif f == 'z':
            h5('Pset_deflate', p, C.c_uint(9))
        elif f == 'f':
            h5('Pset_fletcher32', p)
        elif f == 'o':
            h5('Pset_scaleoffset', p, C.c_int(2), C.c_int(0))
    if fill is not None:
        h5('Pset_fill_value', p, ident('H5T_NATIVE_INT_g'),
           C.byref(C.c_int(fill)))
    space = h5('Screate_simple', C.c_int(2), dims(shape),
               dims(most) if most else None)
    d = h5('Dcreate2', at, name.encode(), ident(kind), space, 0, p, 0)
    rows = rows or range(shape[0])
    cols = cols or range(shape[1])
    data = [value(y, x) for y in rows for x in cols]
    h5('Sselect_hyperslab', space, C.c_int(0), dims((rows[0], cols[0])), None,
       dims((len(rows), len(cols))), None)
    mem = h5('Screate_simple', C.c_int(2), dims((len(rows), len(cols))), None)
    h5('Dwrite', d, ident('H5T_NATIVE_INT_g'), mem, space, 0,
       (C.c_int * len(data))(*data))
    return d


def attribute(d, name, v):
    a = h5('Acreate2', d, name.encode(), ident('H5T_IEEE_F64LE_g'),
           h5('Screate', C.c_int(0)), 0, 0)
    h5('Awrite', a, ident('H5T_NATIVE_DOUBLE_g'), C.byref(C.c_double(v)))
    h5('Aclose', a)


def old(path):
    """What 1.6 wrote: symbol tables, version 1 headers and B-trees."""
    f = create(path, 0)
    g = h5('Gcreate2', f, b'group', 0, 0, 0)
    d = dataset(g, 'inner', chunks=(2, 2), filters='fsz', kind='H5T_STD_I16BE_g')
    attribute(d, 'scale_factor', 0.5)
    h5('Dclose', d)
    h5('Dclose', dataset(f, 'part', chunks=(3, 7), filters='szf', fill=-5,
                         rows=range(4, 9), cols=range(8, 29)))
    h5('Dclose', dataset(f, 'whole', kind='H5T_IEEE_F32BE_g'))
    h5('Lcreate_hard', f, b'/', f, b'/group/loop', 0, 0)
    h5('Fclose', f)


def new(path):
    """One dataset to each of the five indexes of 1.10, with filters and
    without, and enough of them to push the links into a heap."""
    f = create(path, 2)
    for filt in ('', 'z'):
        for name, kw in (
                ('single', dict(chunks=(NY, NX))),
                ('fixed', dict(chunks=(7, 11), most=(50, 100))),
                ('ext0', dict(chunks=(2, 11), most=(UNLIMITED, NX))),
                ('ext1', dict(chunks=(7, 1), most=(NY, UNLIMITED))),
                ('tree', dict(chunks=(2, 2), most=(UNLIMITED, UNLIMITED)))):
            h5('Dclose', dataset(f, name + filt, filters=filt, **kw))
    h5('Dclose', dataset(f, 'implicit', chunks=(7, 11), early=True))
    h5('Fclose', f)


def paged(path):
    """A fixed array of more than 1,024 chunks, which is then in pages,
    and the first of them never written."""
    f = create(path, 2)
    h5('Dclose', dataset(f, 'z', shape=(33, 40), chunks=(1, 1),
                         rows=range(26, 33)))
    h5('Fclose', f)


def paged_ext(path):
    """An extensible array far enough along to be in pages as well."""
    f = create(path, 2)
    h5('Dclose', dataset(f, 'z', shape=(2, 140000), chunks=(2, 1),
                         most=(2, UNLIMITED), kind='H5T_STD_I32LE_g', fill=-1,
                         cols=range(136200, 136230)))
    h5('Fclose', f)


def behind(path):
    """Behind 512 bytes of something else, and small enough to be kept in its
    own header."""
    f = create(path, 0, 512)
    h5('Dclose', dataset(f, 'z', compact=True))
    h5('Fclose', f)


def words(at, name, text, spread=0, count=0):
    """An attribute of text: one string, or `count` of `spread` bytes each."""
    t = h5('Tcopy', ident('H5T_C_S1_g'))
    h5('Tset_size', t, C.c_size_t(spread or len(text)))
    s = h5('Screate_simple', C.c_int(1), dims((count,)), None) if count \
        else h5('Screate', C.c_int(0))
    a = h5('Acreate2', at, name, t, s, 0, 0)
    h5('Awrite', a, t, text)
    h5('Aclose', a)


def described(path):
    """What a file says about itself: groups with attributes, one of them too
    long for a heap, a text to itself, numbers alone and in a row, and a
    quality flag that sorts before what it is about."""
    f = create(path, 2)
    words(f, b'Conventions', b'ODIM_H5/V2_3')
    words(f, b'nodes', b'one   two   three ', 6, 3)
    g = h5('Gcreate2', f, b'what', 0, 0, 0)
    words(g, b'source', b'WMO:10410')
    # More than eight, so that they go into a heap, made in the order of no
    # alphabet; and one over 4 kB, which a heap keeps outside itself.
    p = h5('Pcreate', ident('H5P_CLS_GROUP_CREATE_ID_g'))
    h5('Pset_attr_creation_order', p, C.c_uint(3))
    g = h5('Gcreate2', f, b'how', 0, p, 0)
    for k in b'zulu yankee xray whiskey victor uniform tango sierra'.split():
        words(g, k, b'said ' + k)
    words(g, b'romeo', b'long ' + b'wind ' * 1000 + b'end')
    words(g, b'quebec', b'last')
    d = dataset(f, 'QF1', kind='H5T_STD_U8LE_g')
    h5('Dclose', d)
    d = dataset(f, 'Radiance')
    words(d, b'Units', b'W m-2')
    for name, shape, vals in ((b'alone', (), (7,)), (b'row', (3,), (1, 2, 3))):
        s = h5('Screate_simple', C.c_int(1), dims(shape), None) if shape \
            else h5('Screate', C.c_int(0))
        d = h5('Dcreate2', f, name, ident('H5T_STD_I32LE_g'), s, 0, 0, 0)
        h5('Dwrite', d, ident('H5T_NATIVE_INT_g'), 0, 0, 0,
           (C.c_int * len(vals))(*vals))
    odl = (b'GROUP=SwathStructure\nEND_GROUP=SwathStructure\n'
           b'GROUP=GridStructure\n\tGROUP=GRID_1\n\t\tGridName="g"\n'
           b'\t\tXDim=30\n\t\tGROUP=DataField\n\t\t\tOBJECT=DataField_1\n'
           b'\t\t\t\tDataFieldName="z"\n\t\t\tEND_OBJECT=DataField_1\n'
           b'\t\tEND_GROUP=DataField\n\tEND_GROUP=GRID_1\n'
           b'END_GROUP=GridStructure\nEND\n')
    t = h5('Tcopy', ident('H5T_C_S1_g'))
    h5('Tset_size', t, C.c_size_t(len(odl)))
    d = h5('Dcreate2', f, b'StructMetadata.0', t, h5('Screate', C.c_int(0)),
           0, 0, 0)
    h5('Dwrite', d, t, 0, 0, 0, odl)
    h5('Fclose', f)


def packed(path):
    f = create(path, 0)
    h5('Dclose', dataset(f, 'z', chunks=(NY, NX), filters='o'))
    h5('Fclose', f)


def netcdf(path):
    """NetCDF-4 as its own library writes it, with enough attributes on the
    variable to push them into a heap."""
    def nc(name, *a):
        if getattr(N, 'nc_' + name)(*a):
            raise RuntimeError(name)

    def text(v, k, s):
        nc('put_att_text', f, v, k, C.c_size_t(len(s)), s)

    f, i = C.c_int(), C.c_int()
    nc('create', path.encode(), 0x1000, C.byref(f))
    ids = []
    for k, n in ((b'time', 0), (b'lat', NY), (b'lon', NX), (b'nv', 2)):
        nc('def_dim', f, k, C.c_size_t(n), C.byref(i))
        ids.append(i.value)
    var = {}
    for k, t, over in ((b'lon', 6, (2,)), (b'lat', 5, (1,)), (b'time', 6, (0,)),
                       (b'lat_bnds', 6, (1, 3)), (b't2m', 3, (0, 1, 2))):
        nc('def_var', f, k, t, len(over),
           (C.c_int * len(over))(*[ids[j] for j in over]), C.byref(i))
        var[k] = i.value
    nc('def_var_chunking', f, var[b't2m'], 0, (C.c_size_t * 3)(1, 9, 16))
    nc('def_var_deflate', f, var[b't2m'], 1, 1, 9)
    text(var[b'lon'], b'units', b'degrees_east')
    text(var[b'lat'], b'units', b'degrees_north')
    text(var[b'lat'], b'bounds', b'lat_bnds')
    text(var[b'time'], b'units', b'hours since 2001-01-01')
    v = var[b't2m']
    nc('put_att_short', f, v, b'_FillValue', 3, C.c_size_t(1),
       C.byref(C.c_short(507)))
    for j in range(12):
        text(v, b'note%d' % j, b'something')
    nc('put_att_double', f, v, b'scale_factor', 6, C.c_size_t(1),
       C.byref(C.c_double(0.25)))
    nc('put_att_string', f, v, b'units', C.c_size_t(1),
       (C.c_char_p * 1)(b'K'))
    nc('enddef', f)

    def put(name, shape, vals, t=C.c_double, how='double'):
        nc('put_vara_' + how, f, var[name],
           (C.c_size_t * len(shape))(*[0] * len(shape)),
           (C.c_size_t * len(shape))(*shape), (t * len(vals))(*vals))

    put(b'lon', (NX,), [10 + 0.5 * x for x in range(NX)])
    put(b'lat', (NY,), [-20 + 2.0 * y for y in range(NY)])
    put(b'time', (2,), [0.0, 6.0])
    put(b't2m', (2, NY, NX), [value(y, x) + 5000 * t for t in range(2)
                              for y in range(NY) for x in range(NX)],
        C.c_short, 'short')
    nc('close', f)


def main():
    parts = ['/* hdf5_fixtures.h -- written by tools/mkhdf5fixtures.py; do not '
             'edit.\n *\n * HDF5 files the HDF5 library wrote, deflated.  Each '
             'is NAME, and NAME_RAW\n * is how long it is once inflated. */\n'
             '#ifndef GTY_HDF5_FIXTURES_H\n#define GTY_HDF5_FIXTURES_H\n']
    for make in (old, new, paged, paged_ext, behind, packed, netcdf,
                 described):
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
            path = os.path.join(d, 'f')
            make(path)
            raw = open(path, 'rb').read()
        z = zlib.compress(raw, 9)
        name = 'HDF5_' + make.__name__.upper()
        rows = ['    ' + ' '.join('0x%02x,' % b for b in z[i:i + 12])
                for i in range(0, len(z), 12)]
        parts.append('/* %s */\nenum { %s_RAW = %d };\n'
                     'static const unsigned char %s[] = {\n%s\n};\n'
                     % (' '.join((make.__doc__ or 'Compressed in a way this '
                                  'does not read.').split()),
                        name, len(raw), name, '\n'.join(rows)))
        print('%-16s %7d bytes, %5d deflated' % (name, len(raw), len(z)))
        if len(sys.argv) > 2:
            open(os.path.join(sys.argv[2], name + '.h5'), 'wb').write(raw)
    parts.append('#endif\n')
    with open(OUT, 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(parts))


main()
