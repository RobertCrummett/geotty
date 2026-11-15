# The `.rvr` raster format

`.rvr` is rv's own raster container. It exists so that the viewer's
hard parts — tiling, caching, pyramids, bounded memory — could be finished
before file-format complexity arrived. It is not intended as an interchange
format, and GeoTIFF will not be made to look like it.

Everything is little-endian. All offsets are absolute byte offsets from the
start of the file.

**The magic is `SCINTRVR`, and that is the one place the old name survives.**
This project was called scintilla until 7 September 2026. Everything else
renamed; these eight bytes did not, because they are on disk in every `.rvr`
anybody has written, and changing them would make each of those files
unreadable by the program that wrote them. That trade is not one a viewer
gets to make: rv's first rule is that a raster it has opened is left exactly
as it was found, and refusing to open one it wrote last week is the same
disrespect for somebody's data wearing a different hat. So the field is a
fixed eight-byte tag with a historical spelling, like plenty of others in
this trade, and it is documented here rather than explained away.

This document is the layout, for somebody implementing against it.
[`docs/FORMATS.md`](FORMATS.md) is the reader's side — what this one does
with the fields below, and every other format rv opens.

## Layout

    0                                                header (256 bytes)
    256                                              level table (nlevels x 32)
    align_up(256 + nlevels*32, 4096)                 level 0 tile data
    ...                                              level 1 tile data
    ...                                              level N-1 tile data

## Header

| Offset | Size | Type   | Field                                             |
|-------:|-----:|--------|---------------------------------------------------|
|      0 |    8 | char   | magic, `SCINTRVR`                                 |
|      8 |    4 | u32    | version, currently 1                              |
|     12 |    4 | u32    | datatype: 0 = float32, 1 = float64                |
|     16 |    8 | u64    | width in samples (level 0)                        |
|     24 |    8 | u64    | height in samples (level 0)                       |
|     32 |    4 | u32    | tile width in samples                             |
|     36 |    4 | u32    | tile height in samples                            |
|     40 |   48 | f64[6] | geotransform, GDAL order                          |
|     88 |    8 | f64    | nodata value                                      |
|     96 |    1 | u8     | nodata value is meaningful                        |
|     97 |    1 | u8     | value range below is meaningful                   |
|     98 |    2 | --     | padding, zero                                     |
|    100 |    4 | u32    | number of pyramid levels                          |
|    104 |    8 | f64    | minimum sample value                              |
|    112 |    8 | f64    | maximum sample value                              |
|    120 |    8 | u64    | offset of the level table (currently always 256)  |
|    128 |   64 | char   | CRS identifier, NUL padded, e.g. `EPSG:32755`     |
|    192 |   64 | --     | reserved, zero                                    |

The geotransform maps continuous pixel coordinates to world coordinates:

    x = a[0] + col*a[1] + row*a[2]
    y = a[3] + col*a[4] + row*a[5]

with the origin at the top-left corner of the top-left pixel, so a pixel
center lies at `(col + 0.5, row + 0.5)`.

The stored minimum and maximum let the viewer choose a sensible contrast
immediately, without scanning the file.

## Level table

`nlevels` records of 32 bytes each:

| Offset | Size | Type | Field                          |
|-------:|-----:|------|--------------------------------|
|      0 |    8 | u64  | level width in samples         |
|      8 |    8 | u64  | level height in samples        |
|     16 |    8 | u64  | offset of this level's tiles   |
|     24 |    8 | --   | reserved, zero                 |

Level dimensions are fully determined by the header:

    lw[0] = width,  lh[0] = height
    lw[L] = max(1, ceil(lw[L-1] / 2))

The reader derives them and treats the stored values as a consistency check;
a file whose table disagrees is rejected rather than trusted.

The layout also fixes where the tile data ends, so the reader knows the least
a file can be and refuses one shorter than that. Opening a truncated file
anyway is the worst of the options available: a read past the end fails, the
cache fills the tile with NaN, and the renderer draws NaN as nodata -- so half
a downloaded survey would read as a survey with a hole in it. "No value was
recorded here" is a statement about the ground and "these bytes never arrived"
is a statement about the file, and a viewer that cannot tell them apart is
worse than one that refuses. A file *longer* than the layout requires is fine;
the format says where the tiles end, not where the file does.

## Tile data

Within a level, tiles are stored in row-major order of the tile grid:

    tiles_x = ceil(lw[L] / tile_w)
    tiles_y = ceil(lh[L] / tile_h)
    offset(tx, ty) = level_offset + (ty*tiles_x + tx) * tile_w*tile_h*sizeof(sample)

Each tile holds `tile_w * tile_h` samples in row-major order. Edge tiles are
stored at full size; samples beyond the level's extent are filled with the
nodata value, or with NaN if the file declares none. Padding wastes a little
space and buys a completely uniform read path, which is the right trade for a
format whose job is to make the viewer simple.

## The pyramid invariant

Tiles are the same size at every level and each level is the previous one
decimated by exactly two. Therefore level-L tile `(tx, ty)` is fed by exactly
the four level-(L-1) tiles `(2tx + dx, 2ty + dy)`.

That single property is what makes both the pyramid builder and the viewer's
level switching trivial, and it is worth preserving in any future format
work. Downsampling is a 2x2 mean that skips missing samples; a group with no
valid samples becomes nodata.

## Sample values

Samples are read as float32 regardless of the stored type. A float64 file is
converted on read. NaN always means "no value", whether or not the file
declares a nodata value.

## Creating one

    build\mkraster.exe --size 4096x4096 --nodata -9999 data\survey.rvr
    build\mkraster.exe --size 65536x65536 --pixel 25 data\huge.rvr
    build\mkraster.exe --pattern xy --type f64 --tile 64 data\exact.rvr

`.\tools\mkdata.ps1` writes the standard set with the arguments the rest of
the documentation assumes; the above is for making something else.

The `xy` pattern stores `x + y*width`, so every sample can be checked by
hand; the tests use it for exactly that.
